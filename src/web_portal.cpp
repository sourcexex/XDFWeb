/*
 * HTTP 层
 *
 * 安全约定（这几条是这次加固的重点）：
 *  1) 只接受本热点网段的客户端 —— 上游局域网访问不到这些接口
 *  2) 所有改状态的操作都是 POST 且必须带 CSRF token —— 普通网页无法伪造
 *  3) 所有用户数据进 HTML/JSON 前先转义 —— SSID 里写 <script> 也不会执行
 *  4) 探针请求一律 302 到门户，且永远不返回 204
 */

#include "web_portal.h"

#include <WebServer.h>
#include <WiFi.h>

#include "config.h"
#include "dns_server.h"
#include "log.h"
#include "logo.h"
#include "net_gateway.h"
#include "shortcuts.h"
#include "state.h"
#include "store.h"
#include "util.h"
#include "web_ui.h"

static WebServer server(80);
static uint32_t  s_token = 0;

static String  httpLog[XDF_HTTP_LOG_MAX];
static uint8_t httpLogIdx = 0, httpLogCnt = 0;
static uint32_t httpTotal = 0;

static uint8_t speedBuf[XDF_SPEED_CHUNK];

/* ---------------- 工具 ---------------- */

static String htmlEsc(const String &s) {
  String o;
  o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    switch (c) {
      case '&': o += F("&amp;"); break;
      case '<': o += F("&lt;"); break;
      case '>': o += F("&gt;"); break;
      case '"': o += F("&quot;"); break;
      case '\'': o += F("&#39;"); break;
      default: o += c;
    }
  }
  return o;
}

static String jsonEsc(const String &s) {
  String o;
  o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if (c == '\n') { o += F("\\n"); }
    else if (c == '\r') { o += F("\\r"); }
    else if (c == '\t') { o += F("\\t"); }
    else if ((uint8_t)c < 0x20) { o += ' '; }
    else o += c;
  }
  return o;
}

/* 只服务本热点网段：防止上游局域网把这里当公共 API */
static bool guard() {
  IPAddress c = server.client().remoteIP();
  if (!inApSubnet(c)) {
    LOGW("web", "拒绝非热点网段访问 %s", c.toString().c_str());
    server.send(403, "text/plain; charset=utf-8", "forbidden");
    return false;
  }
  server.client().setNoDelay(true);   // 门户页都是小包，别让 Nagle 攒
  return true;
}

static bool tokenOk() {
  if (!server.hasArg("t")) return false;
  String t = server.arg("t");
  return strtoul(t.c_str(), nullptr, 16) == s_token;
}

static void denyToken() {
  server.send(403, "application/json", "{\"ok\":0,\"err\":\"token\"}");
}

static void logHttp(const String &host, const String &uri) {
  String e;
  e.reserve(host.length() + uri.length() + 12);
  e += (millis() / 1000UL);
  e += "s ";
  e += host;
  e += uri;

  httpLog[httpLogIdx] = e;
  httpLogIdx = (httpLogIdx + 1) % XDF_HTTP_LOG_MAX;
  if (httpLogCnt < XDF_HTTP_LOG_MAX) httpLogCnt++;
  httpTotal++;

  LOGD("web", "请求 %s%s", host.c_str(), uri.c_str());
}

static String logHttpText() {
  String o;
  o.reserve(1200);
  o += "总请求: ";
  o += httpTotal;
  o += "\n\n";
  for (uint8_t i = 0; i < httpLogCnt; i++) {
    uint8_t k = (httpLogIdx + XDF_HTTP_LOG_MAX - httpLogCnt + i) % XDF_HTTP_LOG_MAX;
    o += httpLog[k];
    o += '\n';
  }
  return o;
}

static void sendLogPage(const char *title, const String &text) {
  String h;
  h.reserve(text.length() + 400);
  h += F("<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">");
  h += F("<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
  h += F("<link rel=\"stylesheet\" href=\"/style.css\">");
  h += F("<script src=\"/theme.js\"></script><title>");
  h += title;
  h += F("</title></head><body><div class=\"wrap\"><header><span class=\"logo\"></span><h1>");
  h += title;
  h += F("</h1></header><div class=\"panel\"><div class=\"bd\"><pre>");
  h += htmlEsc(text);
  h += F("</pre></div></div><footer><a href=\"/settings\">返回</a></footer></div>");
  h += F("<button class=\"themebtn\" id=\"themeBtn\" type=\"button\" onclick=\"toggleTheme()\" aria-label=\"切换主题\">☾</button>");
  h += F("</body></html>");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html; charset=utf-8", h);
}

/* ---------------- 页面 ---------------- */

static void handleRoot() {
  if (!guard()) return;
  dns::noteHttp(server.client().remoteIP(), server.hostHeader(), server.uri());

  /* 还没配上游：先引导，配完才是门户 */
  if (g_rt.configMode) {
    server.sendHeader("Location", "/welcome", true);
    server.send(302, "text/plain", "go /welcome");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", PAGE_PORTAL);
}

static void handleWelcome() {
  if (!guard()) return;
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", PAGE_WELCOME);
}

static void handleSettings() {
  if (!guard()) return;
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", PAGE_SETTINGS);
}

static void handleDiag() {
  if (!guard()) return;
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", PAGE_DIAG);
}

static void handleAbout() {
  if (!guard()) return;
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", PAGE_ABOUT);
}

static void handleSaved() {
  if (!guard()) return;
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", PAGE_SAVED);
}

static void handleCss() {
  if (!guard()) return;
  server.sendHeader("Cache-Control", "public, max-age=3600");
  server.send_P(200, "text/css; charset=utf-8", XDF_CSS);
}

/* 作者头像：直接写 flash 里的 PNG 字节 */
static void handleLogo() {
  if (!guard()) return;
  server.sendHeader("Cache-Control", "public, max-age=86400");
  server.send_P(200, "image/png", (PGM_P)LOGO_PNG, LOGO_PNG_LEN);
}

/* 主题脚本：所有页面共用，含默认浅色的初始化 */
static void handleThemeJs() {
  if (!guard()) return;
  server.sendHeader("Cache-Control", "public, max-age=86400");
  server.send_P(200, "application/javascript; charset=utf-8", THEME_JS);
}

/* ---------------- JSON 接口 ---------------- */

static void handleState() {
  if (!guard()) return;

  DnsStats ds = dns::stats();
  char buf[760];
  snprintf(buf, sizeof(buf),
           "{\"sta\":%s,\"cfg\":%s,\"ssid\":\"%s\",\"rssi\":%d,\"ap_ip\":\"%s\","
           "\"ap_ssid\":\"%s\",\"sta_ip\":\"%s\",\"up_dns\":\"%s\",\"clients\":%d,\"uptime_min\":%lu,"
           "\"heap\":%u,\"wild\":%s,\"ht40\":%s,\"ver\":\"%s\",\"extra\":\"%s\","
           "\"dns\":{\"hij\":%lu,\"fwd\":%lu,\"ans\":%lu,\"tmo\":%lu,\"cac\":%lu}}",
           g_rt.staConnected ? "true" : "false",
           g_rt.configMode ? "false" : "true",
           jsonEsc(g_rt.cfgSsid).c_str(),
           g_rt.staConnected ? WiFi.RSSI() : 0,
           g_rt.apIp.toString().c_str(),
           jsonEsc(g_rt.apSsid).c_str(),
           g_rt.staConnected ? WiFi.localIP().toString().c_str() : "-",
           g_rt.staConnected ? WiFi.dnsIP(0).toString().c_str() : "-",
           WiFi.softAPgetStationNum(),
           (unsigned long)((millis() - g_rt.bootMs) / 60000UL),
           (unsigned)ESP.getFreeHeap(),
           g_rt.wildMode ? "true" : "false",
           g_rt.ht40 ? "true" : "false",
           XDF_VERSION,
           jsonEsc(g_rt.cfgExtra).c_str(),
           (unsigned long)ds.hijack, (unsigned long)ds.forward,
           (unsigned long)ds.answered, (unsigned long)ds.timeout,
           (unsigned long)ds.cached);
  server.send(200, "application/json", buf);
}

static void handleToken() {
  if (!guard()) return;
  char buf[32];
  snprintf(buf, sizeof(buf), "{\"t\":\"%08x\"}", (unsigned)s_token);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", buf);
}

/*
 * WiFi 扫描（异步）
 *
 * 同步扫描会把 Web 服务堵住 3-8 秒，热点也跟着中断；期间任何请求都进不来。
 * 改成后台跑：POST /api/scan 立即返回，前端轮询 /api/scan/result。
 *   idle → running → done / failed
 * 驱动失败（-1 上一轮没结束 / -2 报错）会如实带回去，不再伪装成"没有信号"。
 */
enum : uint8_t { SCAN_IDLE = 0, SCAN_RUNNING = 1, SCAN_DONE = 2, SCAN_FAILED = 3 };

static uint8_t  scanState   = SCAN_IDLE;
static uint32_t scanStartMs = 0;
static String   scanJson    = "[]";

/* 同名 SSID 只留信号最强的，按信号从强到弱排 */
static String buildScanJson(int16_t n) {
  static struct { String ssid; int rssi; bool enc; } hits[XDF_SCAN_MAX];
  int hc = 0;

  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    s = trimAscii(s);
    if (s.length() == 0) continue;          // 隐藏网络：没名字，选不了

    int  r = WiFi.RSSI(i);
    bool e = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);

    int k = -1;
    for (int j = 0; j < hc; j++) {
      if (hits[j].ssid == s) { k = j; break; }
    }
    if (k >= 0) {
      if (r > hits[k].rssi) { hits[k].rssi = r; hits[k].enc = e; }
    } else if (hc < XDF_SCAN_MAX) {
      hits[hc].ssid = s;
      hits[hc].rssi = r;
      hits[hc].enc  = e;
      hc++;
    }
  }

  for (int i = 1; i < hc; i++) {
    for (int j = i; j > 0 && hits[j].rssi > hits[j - 1].rssi; j--) {
      auto tmp = hits[j];
      hits[j] = hits[j - 1];
      hits[j - 1] = tmp;
    }
  }

  String out = "[";
  for (int i = 0; i < hc; i++) {
    if (i) out += ',';
    out += "{\"ssid\":\"";
    out += jsonEsc(hits[i].ssid);
    out += "\",\"rssi\":";
    out += String(hits[i].rssi);
    out += ",\"enc\":";
    out += (hits[i].enc ? "1" : "0");
    out += '}';
  }
  out += ']';
  return out;
}

/* 由 web::loop() 每轮驱动一次，不占用请求线程 */
static void scanTick() {
  if (scanState != SCAN_RUNNING) return;

  int16_t n = WiFi.scanComplete();

  if (n == WIFI_SCAN_RUNNING) {
    if (elapsed(scanStartMs, 15000)) {      // 驱动不响应时兜底
      LOGW("web", "扫描超时（15s），放弃本次");
      WiFi.scanDelete();
      scanState = SCAN_FAILED;
      scanJson = "[]";
    }
    return;
  }

  if (n < 0) {
    LOGE("web", "扫描失败 n=%d", (int)n);
    WiFi.scanDelete();
    scanState = SCAN_FAILED;
    scanJson = "[]";
    return;
  }

  scanJson = buildScanJson(n);
  WiFi.scanDelete();
  scanState = SCAN_DONE;
  LOGI("web", "扫描完成：驱动报告 %d 个 AP", (int)n);

  /* 扫描要切信道，可能把上游连接搞断；断了就立刻补一次 */
  if (g_rt.cfgSsid.length() > 0 && WiFi.status() != WL_CONNECTED) {
    LOGW("web", "扫描后上游掉线，触发重连");
    gw::requestReconnect();
  }
}

static void handleScan() {
  if (!guard()) return;

  if (scanState == SCAN_RUNNING) {
    server.send(200, "application/json", "{\"ok\":1,\"state\":\"running\"}");
    return;
  }

  int16_t r = WiFi.scanNetworks(true, false, false, 300);   // async = true
  if (r == WIFI_SCAN_RUNNING) {
    scanState = SCAN_RUNNING;
    scanStartMs = millis();
    scanJson = "[]";
    LOGI("web", "开始扫描 WiFi");
    server.send(200, "application/json", "{\"ok\":1,\"state\":\"running\"}");
    return;
  }

  if (r < 0) {
    LOGE("web", "无法启动扫描 n=%d", (int)r);
    server.send(200, "application/json",
                "{\"ok\":0,\"err\":\"扫描启动失败，请重试\"}");
    return;
  }

  /* 少数情况下异步接口也会直接带结果回来 */
  scanJson = buildScanJson(r);
  WiFi.scanDelete();
  scanState = SCAN_DONE;
  server.send(200, "application/json", "{\"ok\":1,\"state\":\"done\"}");
}

static void handleScanResult() {
  if (!guard()) return;

  scanTick();

  const char *st = "idle";
  if (scanState == SCAN_RUNNING)      st = "running";
  else if (scanState == SCAN_DONE)    st = "done";
  else if (scanState == SCAN_FAILED)  st = "failed";

  String j = "{\"state\":\"";
  j += st;
  j += "\",\"nets\":";
  j += scanJson;
  j += '}';

  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", j);
}

static void handleUpstream() {
  if (!guard()) return;
  if (!tokenOk()) { denyToken(); return; }

  /* 保存后不重启：运行时切上游，失败能立刻反馈 */
  if (!store::saveUpstream(server.arg("ssid"), server.arg("pass"), server.arg("extra"))) {
    LOGW("web", "保存上游被拒：SSID/密码长度不合法");
    server.send(400, "application/json", "{\"ok\":0,\"err\":\"参数不合法\"}");
    return;
  }
  server.send(200, "application/json", "{\"ok\":1}");
  LOGI("web", "保存上游 %s，开始连接", g_rt.cfgSsid.c_str());
  gw::beginUpstream(g_rt.cfgSsid, g_rt.cfgPass);
}

/* 改热点密码：先应答再下发，否则客户端会在收到响应前被踢下线 */
static void handleApPass() {
  if (!guard()) return;
  if (!tokenOk()) { denyToken(); return; }

  if (!store::saveApPass(server.arg("pass"))) {
    server.send(400, "application/json",
                "{\"ok\":0,\"err\":\"密码需要 8-63 位可打印字符\"}");
    LOGW("web", "改热点密码被拒：长度/字符不合法");
    return;
  }
  server.send(200, "application/json", "{\"ok\":1}");
  LOGI("web", "热点密码已更新");
  gw::reapplyAp();
}

static void handleFactory() {
  if (!guard()) return;
  if (!tokenOk()) { denyToken(); return; }

  LOGW("web", "收到恢复出厂请求");
  store::clear();
  server.send(200, "application/json", "{\"ok\":1}");
  rebootSoon(600);
}

static void handleDebug() {
  if (!guard()) return;
  if (!tokenOk()) { denyToken(); return; }

  bool needReboot = false;

  if (server.hasArg("wild")) {
    store::setWild(server.arg("wild") == "1");
  }
  if (server.hasArg("ht40")) {
    bool on = (server.arg("ht40") == "1");
    if (on != g_rt.ht40) {
      store::setHt40(on);
      needReboot = true;
    }
  }

  char buf[96];
  snprintf(buf, sizeof(buf), "{\"ok\":1,\"wild\":%s,\"ht40\":%s,\"reboot\":%s}",
           g_rt.wildMode ? "true" : "false",
           g_rt.ht40 ? "true" : "false",
           needReboot ? "true" : "false");
  LOGI("web", "调试开关 wild=%d ht40=%d 需重启=%d",
       (int)g_rt.wildMode, (int)g_rt.ht40, (int)needReboot);
  server.send(200, "application/json", buf);

  if (needReboot) rebootSoon(XDF_REBOOT_DELAY);
}

static void handleSelfTestStart() {
  if (!guard()) return;
  if (!tokenOk()) { denyToken(); return; }

  dns::selfTestStart(server.hasArg("host") ? server.arg("host") : String("www.baidu.com"));
  LOGI("web", "收到 DNS 自检请求");
  server.send(200, "application/json", "{\"ok\":1}");
}

/* 快捷入口：内置一批（不可改）+ 用户自定义一批（存 NVS） */
static void handleShortcuts() {
  if (!guard()) return;
  String j = "{\"fixed\":\"";
  j += jsonEsc(shortcutsFixedRaw());
  j += "\",\"custom\":\"";
  j += jsonEsc(g_rt.cfgShortcuts);
  j += "\"}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", j);
}

static void handleShortcutsSave() {
  if (!guard()) return;
  if (!tokenOk()) { denyToken(); return; }

  if (!store::saveShortcuts(server.arg("sc"))) {
    LOGW("web", "保存快捷入口被拒：有条目不是 http(s) 链接");
    server.send(400, "application/json",
                "{\"ok\":0,\"err\":\"有条目的链接不是 http(s)\"}");
    return;
  }
  String j = "{\"ok\":1,\"custom\":\"";
  j += jsonEsc(g_rt.cfgShortcuts);
  j += "\"}";
  server.send(200, "application/json", j);
}

static void handleSelfTestResult() {  if (!guard()) return;

  SelfTest r = dns::selfTest();
  char buf[260];
  snprintf(buf, sizeof(buf),
           "{\"state\":%u,\"host\":\"%s\",\"ip\":\"%s\",\"ms\":%lu}",
           (unsigned)r.state, jsonEsc(r.host).c_str(),
           r.ip.toString().c_str(), (unsigned long)r.ms);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", buf);
}

static void handleLogDns() {
  if (!guard()) return;
  sendLogPage("DNS 日志", dns::logText());
}

static void handleLogHttp() {
  if (!guard()) return;
  sendLogPage("请求日志", logHttpText());
}

/* 分块流式下载，用于测速 */
static void handleSpeed() {
  if (!guard()) return;

  long kb = server.hasArg("kb") ? server.arg("kb").toInt() : 1024;
  if (kb < 16) kb = 16;
  if (kb > 8192) kb = 8192;

  size_t total = (size_t)kb * 1024;
  size_t sent = 0;

  server.sendHeader("Cache-Control", "no-store");
  server.chunkResponseBegin("application/octet-stream");
  while (sent < total) {
    size_t n = total - sent;
    if (n > XDF_SPEED_CHUNK) n = XDF_SPEED_CHUNK;
    server.chunkWrite((const char *)speedBuf, n);
    sent += n;
  }
  server.chunkResponseEnd();
}

/* ---------------- 兜底：登录门户 ---------------- */

static void redirectPortal() {
  String loc = String("http://") + g_rt.apIp.toString() + "/";
  server.sendHeader("Location", loc, true);
  server.sendHeader("Cache-Control", "no-store");
  server.send(302, "text/plain", "open portal");
}

static void handleNotFound() {
  if (!guard()) return;

  String host = server.hostHeader();
  String uri = server.uri();
  logHttp(host, uri);

  if (uri == "/favicon.ico") {
    server.send(204, "text/plain", "");
    return;
  }
  dns::noteHttp(server.client().remoteIP(), host, uri);
  redirectPortal();   // 探针请求走到这里 → 302 → 系统判定需要登录
}

/* ---------------- 启动 ---------------- */

void web::start() {
  memset(speedBuf, 0x41, sizeof(speedBuf));

  s_token = esp_random();
  if (s_token == 0) s_token = 0x9E3779B9u;

  server.on("/", handleRoot);
  server.on("/welcome", handleWelcome);
  server.on("/settings", handleSettings);
  server.on("/adv", handleSettings);   // 旧链接仍然可用
  server.on("/about", handleAbout);
  server.on("/diag", handleDiag);
  server.on("/saved", handleSaved);
  server.on("/style.css", handleCss);
  server.on("/theme.js", handleThemeJs);
  server.on("/logo.png", handleLogo);

  server.on("/api/state", handleState);
  server.on("/api/token", handleToken);
  server.on("/api/scan", handleScan);
  server.on("/api/scan/result", handleScanResult);
  server.on("/api/selftest/result", handleSelfTestResult);
  server.on("/api/log/dns", handleLogDns);
  server.on("/api/log/http", handleLogHttp);

  server.on("/api/upstream", HTTP_POST, handleUpstream);
  server.on("/api/apppass", HTTP_POST, handleApPass);
  server.on("/api/shortcuts", HTTP_POST, handleShortcutsSave);  // 必须早于下面的 GET 注册
  server.on("/api/shortcuts", handleShortcuts);
  server.on("/api/factory", HTTP_POST, handleFactory);
  server.on("/api/debug", HTTP_POST, handleDebug);
  server.on("/api/selftest", HTTP_POST, handleSelfTestStart);

  server.on("/speed", handleSpeed);

  server.onNotFound(handleNotFound);
  server.begin();

  LOGI("web", "HTTP 服务启动，CSRF token 已生成");
}

void web::loop() {
  server.handleClient();
  scanTick();
}
