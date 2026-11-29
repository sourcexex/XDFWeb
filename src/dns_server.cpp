/*
 * DNS：门户劫持 + 上游转发
 *
 * 设计要点
 *  1) 只劫持探针域名，其余原样转发 → HTTPS/QUIC 不受影响，速度就是 NAT 的速度
 *  2) pending 表 + 独立上游事务 id → 并发查询、乱序应答、迟到应答互不污染
 *  3) 客户端播种：新客户端接入后先全劫持，直到它真的访问到门户；顺手学会探针域名
 *  4) 只服务本热点网段，不做开放解析器（否则会被当成 DNS 放大器）
 *
 * 并发约定
 *  - g_rt.cfgExtra 由 cfgLock() 保护（DNS 任务读 / HTTP 任务写）
 *  - 播种表、自检状态用 portMUX 临界区保护（都是小结构，不分配内存）
 *  - 缓存只由 dnsTask 访问；外部清理通过 cacheClear() 置标志，避免跨任务改表
 */

#include "dns_server.h"

#include <WiFi.h>
#include <WiFiUdp.h>
#include <ctype.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>

#include "config.h"
#include "log.h"
#include "state.h"
#include "store.h"
#include "util.h"

static WiFiUDP sock;    // 客户端侧 :53
static WiFiUDP upSock;  // 上游侧 :5353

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

/* 去掉 Host 头里可能带的端口 */
static String stripPort(const String &h) {
  int i = h.indexOf(':');
  return i < 0 ? h : h.substring(0, i);
}

/* 调用方保证 h 已小写；额外域名列表需要加锁后逐项比较 */
static bool isProbeHost(const String &h) {
  for (const char *p : PROBE_HOSTS) {
    if (hostMatches(h, p)) return true;
  }

  if (!cfgLock(50)) return false;   // 拿不到锁时最多漏掉自定义域名，不阻塞 DNS
  const String &list = g_rt.cfgExtra;
  int s = 0, n = (int)list.length();
  while (s < n) {
    int c = list.indexOf(',', s);
    if (c < 0) c = n;
    if (c > s) {
      String d = list.substring(s, c);
      if (hostMatches(h, d)) {
        cfgUnlock();
        return true;
      }
    }
    s = c + 1;
  }
  cfgUnlock();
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
static uint32_t logAt[XDF_DNS_LOG_MAX];
static uint8_t logIdx = 0, logCnt = 0;
/* dnsTask 写日志、HTTP 任务读日志；String 扩容期间并发读会踩已释放内存 */
static SemaphoreHandle_t logMux = nullptr;

/* 逐条查询都要走这里：只在真正记录时才分配 String，避免高频查询把堆搅碎 */
static void logAdd(const char *name, bool hijacked) {
  /* 日志页会把每条名字放大显示；截到 96 字节，避免长域名把堆和页面撑大 */
  char shortName[XDF_HOST_MAX + 1];
  snprintf(shortName, sizeof(shortName), "%.*s", XDF_HOST_MAX, name);

  if (logMux) xSemaphoreTake(logMux, portMAX_DELAY);

  uint8_t last = (logIdx + XDF_DNS_LOG_MAX - 1) % XDF_DNS_LOG_MAX;
  if (logCnt > 0 && logHij[last] == hijacked && logName[last] == shortName) {
    logAt[last] = millis();   // 重复查询也刷新"最近劫持"时间
    if (logMux) xSemaphoreGive(logMux);
    return;
  }

  logName[logIdx] = shortName;
  logHij[logIdx] = hijacked;
  logAt[logIdx] = millis();
  logIdx = (logIdx + 1) % XDF_DNS_LOG_MAX;
  if (logCnt < XDF_DNS_LOG_MAX) logCnt++;

  if (logMux) xSemaphoreGive(logMux);
  LOGD("dns", "%s%s", name, hijacked ? "  [H]" : "");
}

String dns::logText() {
  String o;
  o.reserve(XDF_DNS_LOG_MAX * 40);

  if (logMux) xSemaphoreTake(logMux, portMAX_DELAY);
  for (uint8_t i = 0; i < logCnt; i++) {
    uint8_t k = (logIdx + XDF_DNS_LOG_MAX - logCnt + i) % XDF_DNS_LOG_MAX;
    o += logName[k];
    if (logHij[k]) o += F("  [H]");
    o += '\n';
  }
  if (logMux) xSemaphoreGive(logMux);
  return o;
}

/*
 * 学到的探针域名必须是"我们确实劫持过"的 Host。
 * 否则任何热点内程序都能用自定义 Host 请求 /generate_204，
 * 把 bank.com 之类永久写进劫持列表（影响所有客户端）。
 */
static bool wasHijackedRecently(const String &h) {
  if (!logMux || h.length() == 0) return false;

  bool found = false;
  xSemaphoreTake(logMux, portMAX_DELAY);
  for (uint8_t i = 0; i < logCnt; i++) {
    uint8_t k = (logIdx + XDF_DNS_LOG_MAX - logCnt + i) % XDF_DNS_LOG_MAX;
    if (!logHij[k]) continue;
    if (!(logName[k] == h)) continue;
    if (elapsed(logAt[k], 60000UL)) continue;
    found = true;
    break;
  }
  xSemaphoreGive(logMux);
  return found;
}

/* ---------------- 统计 ---------------- */

static DnsStats st;

DnsStats dns::stats() { return st; }

/* ---------------- 应答缓存 ----------------
 * 页面里往往几十个域名，其中不少会重复（CDN、埋点、视频分片）。
 * 缓存住 A 记录能把二次解析压到 0ms，也省掉一次上游往返。
 * 用定长字符数组而不是 String，避免每次查询都动堆。 */

struct CacheEntry {
  char     name[XDF_DNS_NAME_MAX];
  uint32_t ip;
  uint32_t ts;
  uint32_t ttlMs;
  bool     used;
};
static CacheEntry cache[XDF_DNS_CACHE_MAX];
static volatile bool cacheClearReq = false;

void dns::cacheClear() { cacheClearReq = true; }

static void cacheClearNow() {
  for (int i = 0; i < XDF_DNS_CACHE_MAX; i++) {
    cache[i].used = false;
    cache[i].name[0] = 0;
  }
  cacheClearReq = false;
}

static bool cacheLookup(const char *name, uint32_t &ip) {
  for (int i = 0; i < XDF_DNS_CACHE_MAX; i++) {
    if (!cache[i].used) continue;
    if (strcmp(cache[i].name, name) != 0) continue;
    if (elapsed(cache[i].ts, cache[i].ttlMs)) {
      cache[i].used = false;
      return false;
    }
    ip = cache[i].ip;
    return true;
  }
  return false;
}

static void cacheStore(const char *name, uint32_t ip, uint32_t ttlMs) {
  /* 上游 TTL 可能非常短或非常长；夹在 5s-300s 之间，避免频繁回源或长期用旧地址 */
  if (ttlMs < 5000UL) ttlMs = 5000UL;
  if (ttlMs > 300000UL) ttlMs = 300000UL;

  int slot = -1;
  for (int i = 0; i < XDF_DNS_CACHE_MAX; i++) {
    if (cache[i].used && strcmp(cache[i].name, name) == 0) { slot = i; break; }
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

  snprintf(cache[slot].name, sizeof(cache[slot].name), "%s", name);
  cache[slot].ip = ip;
  cache[slot].ts = millis();
  cache[slot].ttlMs = ttlMs;
  cache[slot].used = true;
}

/* ---------------- DNS 报文辅助 ---------------- */

static inline uint16_t rd16(const uint8_t *p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static inline uint32_t rd32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline void wr16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
}

/* 读取（可压缩的）域名，成功后 p 指向名字之后 */
static bool readName(const uint8_t *buf, int len, int &p, char *out, size_t nsz) {
  if (nsz == 0) return false;

  size_t w = 0;
  int pos = p;
  int jumps = 0;
  bool jumped = false;

  while (pos < len) {
    uint8_t l = buf[pos];

    if (l == 0) {
      pos++;
      if (!jumped) p = pos;
      if (w > 0 && out[w - 1] == '.') w--;
      out[w] = 0;
      return true;
    }

    if ((l & 0xC0) == 0xC0) {
      if (pos + 1 >= len) return false;
      int off = ((l & 0x3F) << 8) | buf[pos + 1];
      if (off < 12 || off >= len || ++jumps > 8) return false;   // 指针环/越界/指向头部
      if (!jumped) {
        p = pos + 2;
        jumped = true;
      }
      pos = off;
      continue;
    }

    if (l > 63 || pos + 1 + l > len) return false;
    if (w + l + 2 > nsz) return false;   // 留出 '.' 和 '\0'

    for (int i = 0; i < l; i++) {
      out[w++] = (char)tolower((unsigned char)buf[pos + 1 + i]);
    }
    out[w++] = '.';
    pos += l + 1;
  }
  return false;
}

/*
 * 只跳过名字，不保存内容。
 *
 * 注意返回值：必须返回"原报文里名字之后"的位置。
 * 如果名字是压缩指针，不能返回被指向名字的结束位置 —— 那会跳回 question
 * 段，把问题字段当成 answer 的 TYPE/CLASS 解析，A 记录永远取不到。
 * 之前的实现就栽在这里：正常转发不受影响，但自检和缓存全部失败。
 */
static int skipName(const uint8_t *buf, int len, int p) {
  int pos = p;
  int jumps = 0;
  bool jumped = false;

  while (pos < len) {
    uint8_t l = buf[pos];

    if (l == 0) {
      if (!jumped) return pos + 1;
      return p;   // p 已指向压缩指针之后
    }
    if ((l & 0xC0) == 0xC0) {
      if (pos + 1 >= len) return -1;
      int off = ((l & 0x3F) << 8) | buf[pos + 1];
      if (off < 12 || off >= len || ++jumps > 8) return -1;
      if (!jumped) {
        p = pos + 2;
        jumped = true;
      }
      pos = off;
      continue;
    }
    if (l > 63 || pos + 1 + l > len) return -1;
    pos += l + 1;
  }
  return -1;
}

/* 从应答里同时取出 qname 和第一条 A 记录（含 TTL） */
static bool extractAnswer(const uint8_t *buf, int len, char *name, size_t nsz,
                          uint32_t &ip, uint32_t &ttlMs) {
  if (len < 12) return false;
  if (!(buf[2] & 0x80)) return false;        // 必须是应答
  if (rd16(buf + 4) != 1) return false;      // 只处理单问题应答

  int p = 12;
  if (!readName(buf, len, p, name, nsz)) return false;
  if (p + 4 > len) return false;
  p += 4;                                    // QTYPE + QCLASS

  int an = rd16(buf + 6);
  for (int a = 0; a < an; a++) {
    p = skipName(buf, len, p);
    if (p < 0 || p + 10 > len) return false;

    uint16_t type  = rd16(buf + p);
    uint16_t cls   = rd16(buf + p + 2);
    uint32_t rttl  = rd32(buf + p + 4);
    uint16_t rdlen = rd16(buf + p + 8);
    p += 10;

    if (p + rdlen > len) return false;
    if (type == 1 && cls == 1 && rdlen == 4) {
      ip = rd32(buf + p);
      /* 先夹住再乘，避免大 TTL 乘法溢出成很小的值 */
      ttlMs = (rttl > 300UL) ? 300000UL : (rttl * 1000UL);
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
static portMUX_TYPE seedMux = portMUX_INITIALIZER_UNLOCKED;

static SeedClient *clientFindLocked(uint32_t ip) {
  for (int i = 0; i < XDF_CLIENT_MAX; i++) {
    if (clients[i].used && clients[i].ip == ip) return &clients[i];
  }
  return nullptr;
}

static SeedClient *clientEnsureLocked(uint32_t ip) {
  SeedClient *c = clientFindLocked(ip);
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
  portENTER_CRITICAL(&seedMux);
  for (int i = 0; i < XDF_CLIENT_MAX; i++) clients[i].used = false;
  portEXIT_CRITICAL(&seedMux);
}

void dns::noteHttp(const IPAddress &ip, const String &host, const String &uri) {
  uint32_t a = (uint32_t)ip;
  portENTER_CRITICAL(&seedMux);
  SeedClient *c = clientFindLocked(a);
  if (c) c->seeded = true;
  portEXIT_CRITICAL(&seedMux);

  if (!looksProbePath(uri)) return;

  String h = stripPort(host);
  h = normalizeHost(h);
  if (!h.length()) return;
  if (!wasHijackedRecently(h)) return;   // 只学习真的被我们劫持过的域名
  if (store::addProbeHost(h)) {
    LOGI("dns", "学到探针域名 %s（已写入 NVS）", h.c_str());
  }
}

/* ---------------- 报文处理 ---------------- */

static bool parseQuestion(const uint8_t *buf, int len, char *name, size_t nsz,
                          uint16_t &qtype, int &qend) {
  if (len < 12) return false;
  if (rd16(buf + 4) != 1) return false;      // 只处理单问题查询

  int p = 12;
  if (!readName(buf, len, p, name, nsz)) return false;
  if (p + 4 > len) return false;

  qtype = rd16(buf + p);
  if (rd16(buf + p + 2) != 1) return false;  // 只处理 CLASS IN
  qend = p + 4;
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

struct DnsTargets {
  IPAddress ip[4];
  uint8_t   n = 0;
};

struct Pend {
  bool      used;
  uint16_t  utid;
  uint16_t  ctid;
  uint16_t  qtype;
  IPAddress cip;
  uint16_t  cport;
  uint32_t  ts;
  char      qname[XDF_DNS_NAME_MAX];
  DnsTargets targets;
};
static Pend pend[XDF_PEND_MAX];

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

static bool ipInList(const IPAddress *list, int n, const IPAddress &ip) {
  for (int i = 0; i < n; i++) {
    if (list[i] == ip) return true;
  }
  return false;
}

/* 上游 DHCP DNS → 网关 → 公共 DNS，谁先回都算 */
static void buildTargets(DnsTargets &t) {
  t.n = 0;

  for (int i = 0; i < 2; i++) {
    IPAddress a = WiFi.dnsIP(i);
    if (a != IPAddress(0, 0, 0, 0) && !ipInList(t.ip, t.n, a)) t.ip[t.n++] = a;
  }

  IPAddress g = WiFi.gatewayIP();
  if (g != IPAddress(0, 0, 0, 0) && !ipInList(t.ip, t.n, g)) t.ip[t.n++] = g;

  IPAddress pub(223, 5, 5, 5);
  if (!ipInList(t.ip, t.n, pub) && t.n < 4) t.ip[t.n++] = pub;
}

static void upstreamSend(uint8_t *q, int len, uint16_t utid, const DnsTargets &t) {
  wr16(q, utid);
  for (int i = 0; i < t.n; i++) {
    upSock.beginPacket(t.ip[i], 53);
    upSock.write(q, len);
    upSock.endPacket();
  }
}

/* 事务 id：高位置 1 表示"我们的转发"，其余位随机，低 4 位放 pending 下标 */
static uint16_t nextTid(int idx) {
  uint16_t r = (uint16_t)esp_random();
  return (uint16_t)(0x8000u | ((r & 0x7FFu) << 4) | (uint16_t)(idx & 0x0F));
}

/* 解析失败（长域名、非 IN、QDCOUNT≠1）时也不要丢包：原样转发，只是不劫持/不缓存 */
static void forwardRaw(const uint8_t *qb, int len, const IPAddress &cip, uint16_t cport,
                       const DnsTargets &t) {
  if (len < 12) return;

  Pend *p = pendAlloc();
  uint16_t idx = (uint16_t)(p - pend);
  p->used  = true;
  p->ctid  = rd16(qb);
  p->qtype = 0;
  p->cip   = cip;
  p->cport = cport;
  p->ts    = millis();
  p->qname[0] = 0;
  p->targets  = t;
  p->utid  = nextTid(idx);

  upstreamSend((uint8_t *)qb, len, p->utid, p->targets);
  st.forward++;
}

static void handleQuery(const uint8_t *qb, int len, const IPAddress &cip, uint16_t cport,
                        uint8_t *rb) {
  DnsTargets targets;
  buildTargets(targets);

  char name[XDF_DNS_NAME_MAX];
  uint16_t qtype = 0;
  int qend = 0;
  if (!parseQuestion(qb, len, name, sizeof(name), qtype, qend)) {
    forwardRaw(qb, len, cip, cport, targets);
    return;
  }

  uint16_t ctid = rd16(qb);
  String h(name);

  bool isProbe = isProbeHost(h);
  bool wild = g_rt.wildMode;

  /* 播种判定 + 计数放在同一个临界区里，避免和 noteHttp/clientsReset 交叉 */
  bool seed = false;
  portENTER_CRITICAL(&seedMux);
  SeedClient *c = clientEnsureLocked((uint32_t)cip);
  if (c && !c->seeded && c->qcount < XDF_SEED_MAX_Q &&
      !elapsed(c->firstMs, XDF_SEED_MS)) {
    seed = true;
    if (!isProbe && !wild) c->qcount++;
  }
  portEXIT_CRITICAL(&seedMux);

  bool hijack = wild || isProbe || seed;
  logAdd(name, hijack);

  if (hijack) {
    IPAddress portal = g_rt.apIp;
    if (portal == IPAddress(0, 0, 0, 0)) portal = IPAddress(192, 168, 4, 1);
    int n = buildAnswer(qb, len, qend, qtype, portal, rb, XDF_DNS_BUF);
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
  uint16_t idx = (uint16_t)(p - pend);
  p->used  = true;
  p->ctid  = ctid;
  p->qtype = qtype;
  p->cip   = cip;
  p->cport = cport;
  p->ts    = millis();
  p->targets = targets;
  snprintf(p->qname, sizeof(p->qname), "%s", name);
  p->utid  = nextTid(idx);

  upstreamSend((uint8_t *)qb, len, p->utid, p->targets);
  st.forward++;
}

/* ---------------- 自检 ----------------
 *
 * 早先这里直接调 dns_gethostbyname()。那是 lwIP 的 raw API，必须在 tcpip 线程
 * 或持 core lock 调用；本工程开了 CONFIG_LWIP_TCPIP_CORE_LOCKING 和
 * ESP_LWIP_ASSERT，在 HTTP 线程裸调会直接断言 panic —— 表现就是"点自检就卡退"。
 * 现在请求只置标志，由 dnsTask 自己发查询、收应答，和普通转发走同一条路径。 */

#define ST_TID 0x7F7Fu

static portMUX_TYPE stMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t  stState = ST_IDLE;
static uint8_t  stIp[4] = {0, 0, 0, 0};
static uint32_t stMs = 0;
static bool     stReq = false;
static uint32_t stStart = 0;
static uint32_t stSeq = 0;        // 每次点击自检递增
static uint32_t stActiveSeq = 0;  // 当前这次查询对应的序号
static uint32_t stSentSeq = 0;    // 实际发出的查询序号
static char     stHost[XDF_HOST_MAX] = {0};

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
  String h = trimAscii(host);
  int scheme = h.indexOf("://");
  if (scheme >= 0) h = h.substring(scheme + 3);
  int slash = h.indexOf('/');
  if (slash >= 0) h = h.substring(0, slash);

  h = normalizeHost(h);
  if (!h.length()) h = "www.baidu.com";
  if (h.length() > XDF_HOST_MAX) h = h.substring(0, XDF_HOST_MAX);

  portENTER_CRITICAL(&stMux);
  snprintf(stHost, sizeof(stHost), "%s", h.c_str());
  stIp[0] = 0; stIp[1] = 0; stIp[2] = 0; stIp[3] = 0;
  stMs = 0;
  stStart = millis();
  stState = ST_PENDING;
  stSeq++;
  stActiveSeq = stSeq;   // 立刻让旧应答失效，而不是等 dnsTask 处理新请求
  stReq = true;          // 真正的发送交给 dnsTask，避免跨线程操作 socket
  portEXIT_CRITICAL(&stMux);
}

SelfTest dns::selfTest() {
  uint8_t state;
  uint8_t ip[4];
  uint32_t ms;
  char host[XDF_HOST_MAX];

  portENTER_CRITICAL(&stMux);
  state = stState;
  memcpy(ip, stIp, sizeof(ip));
  ms = stMs;
  snprintf(host, sizeof(host), "%s", stHost);
  portEXIT_CRITICAL(&stMux);

  SelfTest r;
  r.state = state;
  r.host = host;
  r.ms = ms;
  r.ip = IPAddress(ip[0], ip[1], ip[2], ip[3]);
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
    if (cacheClearReq) cacheClearNow();

    /* 自检请求：由本线程发查询，避免跨线程操作 socket */
    bool req = false;
    uint32_t seq = 0;
    char host[XDF_HOST_MAX];
    portENTER_CRITICAL(&stMux);
    if (stReq) {
      req = true;
      stReq = false;
      seq = stActiveSeq;
      snprintf(host, sizeof(host), "%s", stHost);
    }
    portEXIT_CRITICAL(&stMux);

    if (req) {
      DnsTargets stTargets;
      buildTargets(stTargets);
      int qn = buildQuery(host, qb, sizeof(qb), ST_TID);
      if (qn > 0) {
        portENTER_CRITICAL(&stMux);
        stSentSeq = seq;
        portEXIT_CRITICAL(&stMux);
        upstreamSend(qb, qn, ST_TID, stTargets);
        LOGI("dns", "自检查询 %s", host);
      } else {
        LOGE("dns", "自检域名构造失败: %s", host);
        portENTER_CRITICAL(&stMux);
        stState = ST_FAIL;
        stMs = millis() - stStart;
        portEXIT_CRITICAL(&stMux);
      }
    }

    int len = sock.parsePacket();
    if (len > 0) {
      IPAddress cip = sock.remoteIP();
      uint16_t cport = sock.remotePort();
      len = sock.read(qb, sizeof(qb));

      /* 只服务本热点网段：防止被上游网络当成开放解析器 */
      if (len >= 12 && len < (int)sizeof(qb) && inApSubnet(cip)) {
        handleQuery(qb, len, cip, cport, rb);
      }
    }

    for (;;) {
      int n = upSock.parsePacket();
      if (n <= 0) break;
      int rn = upSock.read(rb, sizeof(rb));
      if (rn < 12) continue;
      if (rn >= (int)sizeof(rb)) continue;       // 缓冲被填满，不能当作完整应答
      if (upSock.remotePort() != 53) continue;   // 只接受标准 DNS 端口

      uint16_t utid = rd16(rb);

      if (utid == ST_TID) {            // 自检应答：只记录，不回给客户端
        /* 只接受本次查询真正发往的上游地址，避免伪造应答 */
        DnsTargets stTargets;
        buildTargets(stTargets);
        if (!ipInList(stTargets.ip, stTargets.n, upSock.remoteIP())) continue;

        uint32_t sentSeq = 0;
        bool pending = false;
        portENTER_CRITICAL(&stMux);
        sentSeq = stSentSeq;
        pending = (stState == ST_PENDING) && (stSeq == stActiveSeq) &&
                  (stSentSeq == stSeq);
        portEXIT_CRITICAL(&stMux);

        if (pending) {
          char nm[XDF_DNS_NAME_MAX];
          uint32_t ip4 = 0, ttl = 0;
          bool ok = extractAnswer(rb, rn, nm, sizeof(nm), ip4, ttl);

          char hostLog[XDF_HOST_MAX] = {0};
          uint8_t ipLog[4] = {0, 0, 0, 0};
          uint32_t msLog = 0;
          bool applied = false;

          portENTER_CRITICAL(&stMux);
          /* 期间可能又发起了一次自检：序号对不上就丢弃旧应答 */
          if (stState == ST_PENDING && stSeq == sentSeq &&
              stActiveSeq == sentSeq && stSentSeq == sentSeq) {
            if (ok) {
              stIp[0] = (uint8_t)(ip4 >> 24);
              stIp[1] = (uint8_t)(ip4 >> 16);
              stIp[2] = (uint8_t)(ip4 >> 8);
              stIp[3] = (uint8_t)ip4;
              stState = ST_OK;
            } else {
              stState = ST_FAIL;
            }
            stMs = millis() - stStart;
            snprintf(hostLog, sizeof(hostLog), "%s", stHost);
            memcpy(ipLog, stIp, sizeof(ipLog));
            msLog = stMs;
            applied = true;
          }
          portEXIT_CRITICAL(&stMux);

          if (applied) {
            if (ok) {
              LOGI("dns", "自检成功 %s -> %u.%u.%u.%u（%lu ms）", hostLog,
                   (unsigned)ipLog[0], (unsigned)ipLog[1], (unsigned)ipLog[2],
                   (unsigned)ipLog[3], (unsigned long)msLog);
            } else {
              LOGW("dns", "自检失败 %s", hostLog);
            }
          }
        }
        continue;
      }

      if (!(utid & 0x8000u)) continue;
      int idx = utid & 0x0F;
      if (idx >= XDF_PEND_MAX) continue;

      Pend &p = pend[idx];
      if (!p.used || p.utid != utid) continue;

      /* 应答必须来自本次查询发往的上游地址 */
      if (!ipInList(p.targets.ip, p.targets.n, upSock.remoteIP())) continue;

      char cname[XDF_DNS_NAME_MAX];
      uint32_t ip4 = 0, ttl = 0;
      bool haveA = !(rb[2] & 0x02) &&   // TC=1 时不算可用 A
                   extractAnswer(rb, rn, cname, sizeof(cname), ip4, ttl);

      /*
       * 应答里的 QNAME 必须和查询一致；否则可能是伪造/串包。
       * 缓存键也用查询名（p.qname），不能用应答里的名字。
       */
      if (p.qname[0] && haveA && strcmp(cname, p.qname) != 0) {
        p.used = false;
        continue;
      }

      wr16(rb, p.ctid);
      replyTo(p.cip, p.cport, rb, rn);
      p.used = false;
      st.answered++;

      if (haveA && p.qname[0] && p.qtype == 1) {
        cacheStore(p.qname, ip4, ttl);
      }
    }

    uint32_t now = millis();
    for (int i = 0; i < XDF_PEND_MAX; i++) {
      if (pend[i].used && (now - pend[i].ts) > 2000UL) {
        pend[i].used = false;
        st.timeout++;
      }
    }

    /* 自检超时：3 秒没回就算失败，别让页面一直转圈 */
    bool stTimeout = false;
    char timeoutHost[XDF_HOST_MAX] = {0};
    portENTER_CRITICAL(&stMux);
    if (stState == ST_PENDING && (now - stStart) > 3000UL) {
      stState = ST_FAIL;
      stMs = now - stStart;
      snprintf(timeoutHost, sizeof(timeoutHost), "%s", stHost);
      stTimeout = true;
    }
    portEXIT_CRITICAL(&stMux);

    if (stTimeout) LOGW("dns", "自检超时 %s（3 秒无应答）", timeoutHost);

    delay(1);
  }
}

void dns::start() {
  LOGI("dns", "DNS 任务启动（:53 监听 + 上游转发），日志级别 %d", XDF_LOG_LEVEL);
  if (logMux == nullptr) logMux = xSemaphoreCreateMutex();
  BaseType_t ok = xTaskCreatePinnedToCore(dnsTask, "dns", 4096, nullptr, 2, nullptr, 0);
  if (ok != pdPASS) LOGE("dns", "DNS 任务创建失败");
}
