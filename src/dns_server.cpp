/*
 * DNS：门户劫持 + 上游转发
 *
 * 设计要点
 *  1) 只劫持探针域名，其余原样转发 → HTTPS/QUIC 不受影响，速度就是 NAT 的速度
 *  2) pending 表 + 独立上游事务 id → 并发查询、乱序应答、迟到应答互不污染
 *  3) 客户端播种：新客户端接入后先全劫持，直到它真的访问到门户；顺手学会探针域名
 *  4) 只服务本热点网段，不做开放解析器（否则会被当成 DNS 放大器）
 */

#include "dns_server.h"

#include <WiFi.h>
#include <WiFiUdp.h>

#include "config.h"
#include "log.h"
#include "state.h"
#include "store.h"

static WiFiUDP sock;    // 瀹㈡埛绔晶 :53
static WiFiUDP upSock;  // 涓婃父渚?:5353

/* ---------------- 探针域名 ---------------- */

static const char *const PROBE_HOSTS[] = {
    "connectivitycheck.gstatic.com",
    "connectivitycheck.android.com",
    "clients3.google.com",
    "connect.rom.miui.com",
    "wifi.vivo.com.cn",
    "conn1.oppomobile.com",
    "connectivitycheck.platform.hicloud.com",
    "connectivitycheck.platform.hihonorcloud.com",
    "captive.apple.com",
    "www.msftconnecttest.com",
    "ipv6.msftconnecttest.com",
    "www.msftncsi.com",
    "dns.msftncsi.com",
    "detectportal.firefox.com",
    "connectivity-check.ubuntu.com",
};

static bool hostMatches(const String &h, const char *pat) {
  if (h.equals(pat)) return true;
  return h.endsWith(String(".") + pat);
}

/* 去掉 Host 头里可能带的端口 */
static String stripPort(const String &h) {
  int i = h.indexOf(':');
  return i < 0 ? h : h.substring(0, i);
}

static bool isProbeHost(const String &h) {
  for (const char *p : PROBE_HOSTS) {
    if (hostMatches(h, p)) return true;
  }
  if (g_rt.cfgExtra.length()) {
    int s = 0, n = g_rt.cfgExtra.length();
    while (s < n) {
      int c = g_rt.cfgExtra.indexOf(',', s);
      if (c < 0) c = n;
      String d = g_rt.cfgExtra.substring(s, c);
      d.trim();
      if (d.length() && hostMatches(h, d.c_str())) return true;
      s = c + 1;
    }
  }
  return false;
}

static bool looksProbePath(const String &p) {
  return p.indexOf("generate_204") >= 0 || p.indexOf("gen_204") >= 0 ||
         p.indexOf("hotspot-detect") >= 0 || p.indexOf("connecttest") >= 0 ||
         p.indexOf("ncsi") >= 0 || p.indexOf("success.txt") >= 0;
}

/* ---------------- 日志 ---------------- */

static String logName[XDF_DNS_LOG_MAX];
static bool   logHij[XDF_DNS_LOG_MAX];
static uint8_t logIdx = 0, logCnt = 0;

/* 逐条查询都要走这里：只在真正记录时才分配 String，避免高频查询把堆搅碎 */
static void logAdd(const char *name, bool hijacked) {
  uint8_t last = (logIdx + XDF_DNS_LOG_MAX - 1) % XDF_DNS_LOG_MAX;
  if (logCnt > 0 && logHij[last] == hijacked && logName[last] == name) return;

  logName[logIdx] = name;
  logHij[logIdx] = hijacked;
  logIdx = (logIdx + 1) % XDF_DNS_LOG_MAX;
  if (logCnt < XDF_DNS_LOG_MAX) logCnt++;

  LOGD("dns", "%s%s", name, hijacked ? "  [H]" : "");
}

String dns::logText() {
  String o;
  o.reserve(XDF_DNS_LOG_MAX * 40);
  for (uint8_t i = 0; i < logCnt; i++) {
    uint8_t k = (logIdx + XDF_DNS_LOG_MAX - logCnt + i) % XDF_DNS_LOG_MAX;
    o += logName[k];
    if (logHij[k]) o += F("  [H]");
    o += '\n';
  }
  return o;
}

/* ---------------- 统计 ---------------- */

static DnsStats st;

DnsStats dns::stats() { return st; }

/* ---------------- 应答缓存 ----------------
 * 页面里往往几十个域名，其中不少会重复（CDN、埋点、视频分片）。
 * 缓存住 A 记录能把二次解析压到 0ms，也省掉一次上游往返。 */

struct CacheEntry {
  String   name;
  uint32_t ip;
  uint32_t ts;
  bool     used;
};
static CacheEntry cache[XDF_DNS_CACHE_MAX];

static bool cacheLookup(const char *name, uint32_t &ip) {
  for (int i = 0; i < XDF_DNS_CACHE_MAX; i++) {
    if (!cache[i].used) continue;
    if (cache[i].name != name) continue;
    if (elapsed(cache[i].ts, XDF_DNS_CACHE_TTL)) { cache[i].used = false; return false; }
    ip = cache[i].ip;
    return true;
  }
  return false;
}

static void cacheStore(const char *name, uint32_t ip) {
  int slot = -1;
  for (int i = 0; i < XDF_DNS_CACHE_MAX; i++) {
    if (cache[i].used && cache[i].name == name) { slot = i; break; }
  }
  if (slot < 0) {
    for (int i = 0; i < XDF_DNS_CACHE_MAX; i++) {
      if (!cache[i].used) { slot = i; break; }
    }
  }
  if (slot < 0) {
    slot = 0;
    for (int i = 1; i < XDF_DNS_CACHE_MAX; i++) {
      if ((int32_t)(cache[i].ts - cache[slot].ts) < 0) slot = i;
    }
  }
  cache[slot].name = name;
  cache[slot].ip = ip;
  cache[slot].ts = millis();
  cache[slot].used = true;
}

/* 从应答里同时取出 qname 和第一条 A 记录 */
static bool extractAnswer(const uint8_t *buf, int len, char *name, size_t nsz, uint32_t &ip) {
  if (len < 12) return false;

  int p = 12;
  size_t w = 0;
  while (p < len) {
    uint8_t l = buf[p];
    if (l == 0) { p++; break; }
    if ((l & 0xC0) == 0xC0) { p += 2; break; }
    if (p + 1 + l > len) return false;
    for (int i = 0; i < l; i++) {
      if (w + 1 < nsz) name[w++] = (char)tolower(buf[p + 1 + i]);
    }
    if (w + 1 < nsz) name[w++] = '.';
    p += l + 1;
  }
  if (w > 0 && name[w - 1] == '.') w--;
  name[w] = 0;

  p += 4;  // qtype + qclass
  int an = (buf[6] << 8) | buf[7];

  for (int a = 0; a < an && p < len; a++) {
    while (p < len) {
      uint8_t l = buf[p];
      if (l == 0) { p++; break; }
      if ((l & 0xC0) == 0xC0) { p += 2; break; }
      p += l + 1;
    }
    if (p + 10 > len) return false;
    uint16_t type  = ((uint16_t)buf[p] << 8) | buf[p + 1];
    uint16_t rdlen = ((uint16_t)buf[p + 8] << 8) | buf[p + 9];
    p += 10;
    if (p + rdlen > len) return false;
    if (type == 1 && rdlen == 4) {
      ip = ((uint32_t)buf[p] << 24) | ((uint32_t)buf[p + 1] << 16) |
           ((uint32_t)buf[p + 2] << 8) | buf[p + 3];
      return true;
    }
    p += rdlen;
  }
  return false;
}

/* ---------------- 客户端播种 ---------------- */

struct SeedClient {
  uint32_t ip;
  uint32_t firstMs;
  uint8_t  qcount;
  bool     used;
  bool     seeded;
};
static SeedClient clients[XDF_CLIENT_MAX];

static SeedClient *clientFind(uint32_t ip) {
  for (int i = 0; i < XDF_CLIENT_MAX; i++) {
    if (clients[i].used && clients[i].ip == ip) return &clients[i];
  }
  return nullptr;
}

static SeedClient *clientEnsure(uint32_t ip) {
  SeedClient *c = clientFind(ip);
  if (c) return c;
  for (int i = 0; i < XDF_CLIENT_MAX; i++) {
    if (!clients[i].used) {
      clients[i] = {ip, millis(), 0, true, false};
      return &clients[i];
    }
  }
  int oldest = 0;
  for (int i = 1; i < XDF_CLIENT_MAX; i++) {
    if ((int32_t)(clients[i].firstMs - clients[oldest].firstMs) < 0) oldest = i;
  }
  clients[oldest] = {ip, millis(), 0, true, false};
  return &clients[oldest];
}

void dns::clientsReset() {
  for (int i = 0; i < XDF_CLIENT_MAX; i++) clients[i].used = false;
}

void dns::noteHttp(const IPAddress &ip, const String &host, const String &uri) {
  SeedClient *c = clientFind((uint32_t)ip);
  if (c) c->seeded = true;

  if (!looksProbePath(uri)) return;

  String h = stripPort(host);
  h.trim();
  h.toLowerCase();
  if (!h.length()) return;
  if (store::addProbeHost(h)) {
    LOGI("dns", "学到探针域名 %s（已写入 NVS）", h.c_str());
  }
}

/* ---------------- 报文处理 ---------------- */

static bool parseQuestion(const uint8_t *buf, int len, char *name, size_t nsz,
                          uint16_t &qtype, int &qend) {
  if (len < 12) return false;

  int p = 12;
  size_t w = 0;
  while (p < len) {
    uint8_t l = buf[p];
    if (l == 0) { p++; break; }
    if ((l & 0xC0) == 0xC0) { p += 2; break; }   // 鍘嬬缉鎸囬拡锛氭煡璇㈤噷鍩烘湰涓嶄細鍑虹幇
    if (p + 1 + l > len) return false;
    for (int i = 0; i < l; i++) {
      char c = (char)tolower(buf[p + 1 + i]);
      if (w + 1 < nsz) name[w++] = c;
    }
    if (w + 1 < nsz) name[w++] = '.';
    p += l + 1;
  }
  if (w > 0 && name[w - 1] == '.') w--;
  name[w] = 0;

  if (p + 4 > len) return false;
  qtype = ((uint16_t)buf[p] << 8) | buf[p + 1];
  qend  = p + 4;
  return true;
}

/* A 记录指向网关；其它类型给空答案，让客户端快速回落 IPv4 */
static int buildAnswer(const uint8_t *req, int len, int qend, uint16_t qtype,
                       const IPAddress &ip, uint8_t *out, int cap) {
  if (qend > len || qend + 16 > cap) return 0;

  memcpy(out, req, qend);
  out[2] = 0x81;                     // QR=1, AA=1, RD=1
  out[3] = 0x80;                     // RA=1, RCODE=0
  bool isA = (qtype == 1);
  out[6] = 0; out[7] = isA ? 1 : 0;  // ANCOUNT
  out[8] = 0; out[9] = 0;            // NSCOUNT
  out[10] = 0; out[11] = 0;          // ARCOUNT
  if (!isA) return qend;

  int p = qend;
  out[p++] = 0xC0; out[p++] = 0x0C;
  out[p++] = 0x00; out[p++] = 0x01;  // TYPE A
  out[p++] = 0x00; out[p++] = 0x01;  // CLASS IN
  out[p++] = 0x00; out[p++] = 0x00; out[p++] = 0x00; out[p++] = 0x3C;  // TTL 60
  out[p++] = 0x00; out[p++] = 0x04;
  out[p++] = ip[0]; out[p++] = ip[1]; out[p++] = ip[2]; out[p++] = ip[3];
  return p;
}

/* ---------------- 上游转发 ---------------- */

struct Pend {
  bool      used;
  uint16_t  utid;
  uint16_t  ctid;
  IPAddress cip;
  uint16_t  cport;
  uint32_t  ts;
};
static Pend pend[XDF_PEND_MAX];
static uint16_t pendGen = 0;

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static inline void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

static void replyTo(const IPAddress &ip, uint16_t port, const uint8_t *d, int n) {
  sock.beginPacket(ip, port);
  sock.write(d, n);
  sock.endPacket();
}

static Pend *pendAlloc() {
  for (int i = 0; i < XDF_PEND_MAX; i++) {
    if (!pend[i].used) return &pend[i];
  }
  int oldest = 0;
  for (int i = 1; i < XDF_PEND_MAX; i++) {
    if ((int32_t)(pend[i].ts - pend[oldest].ts) < 0) oldest = i;
  }
  return &pend[oldest];
}

/* 上游 DHCP DNS → 网关 → 公共 DNS，谁先回都算 */
static void upstreamSend(uint8_t *q, int len, uint16_t utid) {
  wr16(q, utid);

  IPAddress cand[3];
  int n = 0;
  IPAddress a = WiFi.dnsIP(0);
  if (a != IPAddress(0, 0, 0, 0)) cand[n++] = a;
  IPAddress g = WiFi.gatewayIP();
  if (g != IPAddress(0, 0, 0, 0) && g != a) cand[n++] = g;
  cand[n++] = IPAddress(223, 5, 5, 5);

  for (int i = 0; i < n; i++) {
    upSock.beginPacket(cand[i], 53);
    upSock.write(q, len);
    upSock.endPacket();
  }
}

static void handleQuery(const uint8_t *qb, int len, const IPAddress &cip, uint16_t cport,
                        uint8_t *rb) {
  char name[XDF_HOST_MAX + 32];
  uint16_t qtype = 0;
  int qend = 0;
  if (!parseQuestion(qb, len, name, sizeof(name), qtype, qend)) return;

  uint16_t ctid = rd16(qb);
  String h(name);

  SeedClient *c = clientEnsure((uint32_t)cip);
  bool isProbe = isProbeHost(h);
  bool seed = c && !c->seeded && c->qcount < XDF_SEED_MAX_Q && !elapsed(c->firstMs, XDF_SEED_MS);
  if (seed && !isProbe && !g_rt.wildMode) c->qcount++;

  bool hijack = g_rt.wildMode || isProbe || seed;
  logAdd(name, hijack);

  if (hijack) {
    int n = buildAnswer(qb, len, qend, qtype, g_rt.apIp, rb, XDF_DNS_BUF);
    if (n > 0) replyTo(cip, cport, rb, n);
    st.hijack++;
    return;
  }

  /* 命中缓存就立即返回，不再打扰上游 */
  if (qtype == 1) {
    uint32_t ip4 = 0;
    if (cacheLookup(name, ip4)) {
      IPAddress cached((uint8_t)(ip4 >> 24), (uint8_t)(ip4 >> 16),
                       (uint8_t)(ip4 >> 8), (uint8_t)ip4);
      int n = buildAnswer(qb, len, qend, qtype, cached, rb, XDF_DNS_BUF);
      if (n > 0) replyTo(cip, cport, rb, n);
      st.cached++;
      return;
    }
  }

  Pend *p = pendAlloc();
  pendGen = (uint16_t)((pendGen + 1) & 0x7FF);
  p->used  = true;
  p->ctid  = ctid;
  p->utid  = (uint16_t)(0x8000u | (uint16_t)(pendGen << 4) | (uint16_t)(p - pend));
  p->cip   = cip;
  p->cport = cport;
  p->ts    = millis();
  upstreamSend((uint8_t *)qb, len, p->utid);
  st.forward++;
}

/* 自检：走自己的 DNS 转发器，不碰 lwIP 原始 API
 *
 * 早先这里直接调 dns_gethostbyname()。那是 lwIP 的 raw API，必须在 tcpip 线程
 * 或持 core lock 调用；本工程开了 CONFIG_LWIP_TCPIP_CORE_LOCKING 和
 * ESP_LWIP_ASSERT，在 HTTP 线程裸调会直接断言 panic —— 表现就是"点自检就卡退"。
 * 现在请求只置标志，由 dnsTask 自己发查询、收应答，和普通转发走同一条路径。 */

#define ST_TID 0x7F7Fu

static volatile uint8_t  stState = ST_IDLE;
static volatile uint8_t  stIp[4] = {0, 0, 0, 0};
static volatile uint32_t stMs = 0;
static volatile bool     stReq = false;
static uint32_t          stStart = 0;
static char              stHost[XDF_HOST_MAX] = {0};

/* 构造一条 A 查询：12 字节头 + QNAME + QTYPE/QCLASS */
static int buildQuery(const char *host, uint8_t *out, int cap, uint16_t tid) {
  if (cap < 32) return 0;

  memset(out, 0, 12);
  out[0] = (uint8_t)(tid >> 8);
  out[1] = (uint8_t)(tid & 0xFF);
  out[2] = 0x01;                 // RD
  out[4] = 0; out[5] = 1;        // QDCOUNT

  int p = 12;
  const char *s = host;
  while (*s) {
    if (p >= cap - 8) return 0;
    const char *dot = strchr(s, '.');
    int len = dot ? (int)(dot - s) : (int)strlen(s);
    if (len <= 0 || len > 63) return 0;
    out[p++] = (uint8_t)len;
    memcpy(out + p, s, len);
    p += len;
    s += len;
    if (*s == '.') s++;
  }
  out[p++] = 0;
  out[p++] = 0; out[p++] = 1;    // TYPE A
  out[p++] = 0; out[p++] = 1;    // CLASS IN
  return p;
}

void dns::selfTestStart(const String &host) {
  String h = host;
  h.trim();
  if (!h.length()) h = "www.baidu.com";
  if (h.length() > XDF_HOST_MAX) h = h.substring(0, XDF_HOST_MAX);

  strncpy(stHost, h.c_str(), sizeof(stHost) - 1);
  stHost[sizeof(stHost) - 1] = 0;

  stIp[0] = 0;
  stIp[1] = 0;
  stIp[2] = 0;
  stIp[3] = 0;
  stMs = 0;
  stStart = millis();
  stState = ST_PENDING;
  stReq = true;   // 真正的发送交给 dnsTask，避免跨线程操作 socket
}

SelfTest dns::selfTest() {
  SelfTest r;
  r.state = stState;
  r.host = stHost;
  r.ms = stMs;
  r.ip = IPAddress((uint8_t)stIp[0], (uint8_t)stIp[1], (uint8_t)stIp[2], (uint8_t)stIp[3]);
  return r;
}

/* ---------------- 主循环任务 ---------------- */

static void dnsTask(void *) {
  /* 绑定失败就重试，不要让 DNS 静默死掉 */
  for (;;) {
    if (sock.begin(53)) break;
    LOGE("dns", "绑定 :53 失败，1 秒后重试");
    delay(1000);
  }
  if (!upSock.begin(5353)) {
    LOGW("dns", "绑定 :5353 失败，上游转发可能异常");
  }

  static uint8_t qb[XDF_DNS_BUF];
  static uint8_t rb[XDF_DNS_BUF];

  for (;;) {
    /* 自检请求：由本线程发查询，避免跨线程操作 socket */
    if (stReq) {
      stReq = false;
      int qn = buildQuery(stHost, qb, sizeof(qb), ST_TID);
      if (qn > 0) {
        upstreamSend(qb, qn, ST_TID);
        LOGI("dns", "自检查询 %s", stHost);
      } else {
        LOGE("dns", "自检域名构造失败: %s", stHost);
        stState = ST_FAIL;
        stMs = millis() - stStart;
      }
    }

    int len = sock.parsePacket();
    if (len > 0) {
      IPAddress cip = sock.remoteIP();
      uint16_t cport = sock.remotePort();
      len = sock.read(qb, sizeof(qb));

/* 只服务本热点网段：防止被上游网络当成开放解析器 */
      if (len >= 12 && inApSubnet(cip)) {
        handleQuery(qb, len, cip, cport, rb);
      }
    }

    for (;;) {
      int n = upSock.parsePacket();
      if (n <= 0) break;
      int rn = upSock.read(rb, sizeof(rb));
      if (rn < 12) continue;

      uint16_t utid = rd16(rb);

      if (utid == ST_TID) {            // 自检应答：只记录，不回给客户端
        if (stState == ST_PENDING) {
          char nm[XDF_HOST_MAX];
          uint32_t ip4 = 0;
          if (extractAnswer(rb, rn, nm, sizeof(nm), ip4)) {
            stIp[0] = (uint8_t)(ip4 >> 24);
            stIp[1] = (uint8_t)(ip4 >> 16);
            stIp[2] = (uint8_t)(ip4 >> 8);
            stIp[3] = (uint8_t)ip4;
            stState = ST_OK;
          } else {
            stState = ST_FAIL;
          }
          stMs = millis() - stStart;
          if (stState == ST_OK) {
            LOGI("dns", "自检成功 %s -> %u.%u.%u.%u（%lu ms）", stHost,
                 stIp[0], stIp[1], stIp[2], stIp[3], (unsigned long)stMs);
          } else {
            LOGW("dns", "自检失败 %s（%lu ms）", stHost, (unsigned long)stMs);
          }
        }
        continue;
      }

      if (!(utid & 0x8000u)) continue;
      int idx = utid & 0x0F;
      if (idx >= XDF_PEND_MAX) continue;

      Pend &p = pend[idx];
      if (!p.used || p.utid != utid) continue;

      wr16(rb, p.ctid);
      replyTo(p.cip, p.cport, rb, rn);
      p.used = false;
      st.answered++;

      char cname[XDF_HOST_MAX];
      uint32_t ip4 = 0;
      if (extractAnswer(rb, rn, cname, sizeof(cname), ip4)) cacheStore(cname, ip4);
    }

    uint32_t now = millis();
    for (int i = 0; i < XDF_PEND_MAX; i++) {
      if (pend[i].used && (now - pend[i].ts) > 2000UL) {
        pend[i].used = false;
        st.timeout++;
      }
    }

    /* 自检超时：3 秒没回就算失败，别让页面一直转圈 */
    if (stState == ST_PENDING && (now - stStart) > 3000UL) {
      stState = ST_FAIL;
      stMs = now - stStart;
      LOGW("dns", "自检超时 %s（3 秒无应答）", stHost);
    }

    delay(1);
  }
}

void dns::start() {
  LOGI("dns", "DNS 任务启动（:53 监听 + 上游转发），日志级别 %d", XDF_LOG_LEVEL);
  xTaskCreatePinnedToCore(dnsTask, "dns", 4096, nullptr, 2, nullptr, 0);
}
