/*
 * DNS锛氶棬鎴峰姭鎸?+ 涓婃父杞彂
 *
 * 璁捐瑕佺偣
 *  1) 鍙姭鎸佹帰閽堝煙鍚嶏紝鍏朵綑鍘熸牱杞彂 鈫?HTTPS/QUIC 涓嶅彈褰卞搷锛岄€熷害灏辨槸 NAT 鐨勯€熷害
 *  2) pending 琛?+ 鐙珛涓婃父浜嬪姟 id 鈫?骞跺彂鏌ヨ銆佷贡搴忓簲绛斻€佽繜鍒板簲绛斾簰涓嶆薄鏌? *  3) 瀹㈡埛绔挱绉嶏細鏂板鎴风鎺ュ叆鍚庡厛鍏ㄥ姭鎸侊紝鐩村埌瀹冪湡鐨勮闂埌闂ㄦ埛锛涢『鎵嬪浼氭帰閽堝煙鍚? *  4) 鍙湇鍔℃湰鐑偣缃戞锛屼笉鍋氬紑鏀捐В鏋愬櫒锛堝惁鍒欎細琚綋鎴?DNS 鏀惧ぇ鍣級
 */

#include "dns_server.h"

#include <WiFi.h>
#include <WiFiUdp.h>
#include <lwip/dns.h>
#include <lwip/ip_addr.h>

#include "config.h"
#include "state.h"
#include "store.h"

static WiFiUDP sock;    // 瀹㈡埛绔晶 :53
static WiFiUDP upSock;  // 涓婃父渚?:5353

/* ---------------- 鎺㈤拡鍩熷悕 ---------------- */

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

/* 鍘绘帀 Host 澶撮噷鍙兘甯︾殑绔彛 */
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

/* ---------------- 鏃ュ織 ---------------- */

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

  Serial.printf("[DNS] %s%s\n", name, hijacked ? "  [H]" : "");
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

/* ---------------- 缁熻 ---------------- */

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

/* ---------------- 瀹㈡埛绔挱绉?---------------- */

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
    Serial.printf("[DNS] learned probe host: %s\n", h.c_str());
  }
}

/* ---------------- 鎶ユ枃澶勭悊 ---------------- */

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

/* A 璁板綍鎸囧悜缃戝叧锛涘叾瀹冪被鍨嬬粰绌虹瓟妗堬紝璁╁鎴风蹇€熷洖钀?IPv4 */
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

/* ---------------- 涓婃父杞彂 ---------------- */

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

/* 涓婃父 DHCP DNS 鈫?缃戝叧 鈫?鍏叡 DNS锛岃皝鍏堝洖閮界畻 */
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

/* 鑷锛氱敤 lwIP 鐨勫紓姝ヨВ鏋愶紝澶辫触涔熶笉浼氬崱浣?loop */
static volatile uint8_t  stState = ST_IDLE;
static volatile uint8_t  stIp[4] = {0, 0, 0, 0};
static volatile uint32_t stMs = 0;
static uint32_t          stStart = 0;
static char              stHost[XDF_HOST_MAX] = {0};

static void stCallback(const char *name, const ip_addr_t *addr, void *arg) {
  (void)name;
  (void)arg;
  if (addr != nullptr && IP_IS_V4(addr)) {
    const ip4_addr_t *a = ip_2_ip4(addr);
    stIp[0] = ip4_addr1_16(a);
    stIp[1] = ip4_addr2_16(a);
    stIp[2] = ip4_addr3_16(a);
    stIp[3] = ip4_addr4_16(a);
    stState = ST_OK;
  } else {
    stState = ST_FAIL;
  }
  stMs = millis() - stStart;
}

void dns::selfTestStart(const String &host) {
  String h = host;
  h.trim();
  if (!h.length()) h = "www.baidu.com";
  if (h.length() > XDF_HOST_MAX) h = h.substring(0, XDF_HOST_MAX);

  strncpy(stHost, h.c_str(), sizeof(stHost) - 1);
  stHost[sizeof(stHost) - 1] = 0;
  stMs = 0;
  stStart = millis();
  stState = ST_PENDING;

  ip_addr_t addr;
  err_t e = dns_gethostbyname(stHost, &addr, stCallback, nullptr);
  if (e == ERR_OK) {
    const ip4_addr_t *a = ip_2_ip4(&addr);
    stIp[0] = ip4_addr1_16(a);
    stIp[1] = ip4_addr2_16(a);
    stIp[2] = ip4_addr3_16(a);
    stIp[3] = ip4_addr4_16(a);
    stState = ST_OK;
    stMs = millis() - stStart;
  } else if (e != ERR_INPROGRESS) {
    stState = ST_FAIL;
  } else {
    Serial.printf("[DNS] selftest pending: %s\n", stHost);
  }
}

SelfTest dns::selfTest() {
  SelfTest r;
  r.state = stState;
  r.host = stHost;
  r.ms = stMs;
  r.ip = IPAddress((uint8_t)stIp[0], (uint8_t)stIp[1], (uint8_t)stIp[2], (uint8_t)stIp[3]);
  return r;
}

/* ---------------- 涓诲惊鐜换鍔?---------------- */

static void dnsTask(void *) {
  /* 绑定失败就重试，不要让 DNS 静默死掉 */
  for (;;) {
    if (sock.begin(53)) break;
    Serial.println("[DNS] bind :53 failed, retry");
    delay(1000);
  }
  if (!upSock.begin(5353)) {
    Serial.println("[DNS] bind :5353 failed");
  }

  static uint8_t qb[XDF_DNS_BUF];
  static uint8_t rb[XDF_DNS_BUF];

  for (;;) {
    int len = sock.parsePacket();
    if (len > 0) {
      IPAddress cip = sock.remoteIP();
      uint16_t cport = sock.remotePort();
      len = sock.read(qb, sizeof(qb));

      /* 鍙湇鍔℃湰鐑偣缃戞锛氶槻姝㈣涓婃父缃戠粶褰撴垚寮€鏀捐В鏋愬櫒 */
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

    delay(1);
  }
}

void dns::start() {
  xTaskCreatePinnedToCore(dnsTask, "dns", 4096, nullptr, 2, nullptr, 0);
}
