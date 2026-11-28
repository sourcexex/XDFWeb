#include "net_gateway.h"

#include <WiFi.h>
#include <esp_err.h>
#include <esp_netif.h>
#include <esp_wifi.h>

#include "config.h"
#include "dns_server.h"
#include "log.h"
#include "state.h"
#include "store.h"

static int      lastClients = -1;
static uint8_t  failCount = 0;
static uint32_t nextTryAt = 0;

static bool     naptOn = false;
static uint32_t naptRetryAt = 0;
static uint32_t subnetCheckAt = 0;
static uint32_t finishRetryAt = 0;

static bool     apReapplyPending = false;
static uint32_t apReapplyAt = 0;

/* 断线重连退避：5s → 10s → 20s → 30s（封顶），连上即清零 */
static const uint32_t BACKOFF_MS[] = {5000, 10000, 20000, 30000};

static String buildApSsid() {
  uint64_t mac = ESP.getEfuseMac();
  char sfx[8];
  snprintf(sfx, sizeof(sfx), "%04X", (unsigned)((mac >> 32) & 0xFFFF));
  return String(XDF_AP_PREFIX) + "-" + sfx;
}

static bool sameSubnet24(const IPAddress &a, const IPAddress &b) {
  return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

/* 40MHz 只影响"网关↔设备"这段空口；能不能真跑 40M 还取决于对端。
 * 实验性开关，出错可以长按 BOOT 恢复出厂。 */
static void applyBandwidth() {
  if (!g_rt.ht40) return;

  esp_err_t e = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT40);
  if (e != ESP_OK) LOGW("net", "AP 设 HT40 失败: %s", esp_err_to_name(e));

  if (g_rt.cfgSsid.length() > 0) {
    e = esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT40);
    if (e != ESP_OK) LOGW("net", "STA 设 HT40 失败: %s", esp_err_to_name(e));
  }
  LOGI("net", "频宽设为 HT40");
}

/*
 * 启动/重启热点。
 *
 * 原实现直接把 WiFi.softAPIP() 写回 g_rt.apIp：一旦 softAP 启动失败，
 * 这里会拿到 0.0.0.0，随后 inApSubnet() 对所有客户端都返回 false，
 * DNS 和 HTTP 看起来就"突然全死了"。现在只有在拿到有效地址时才更新。
 */
static bool startAp() {
  if (!WiFi.softAPConfig(g_rt.apIp, g_rt.apIp, IPAddress(255, 255, 255, 0))) {
    LOGE("net", "softAPConfig 失败，继续尝试启动热点");
  }
  if (!WiFi.softAP(g_rt.apSsid.c_str(), g_rt.apPass.c_str(), 6, false, XDF_AP_MAX_CONN)) {
    LOGE("net", "softAP 启动失败 ssid=%s", g_rt.apSsid.c_str());
    return false;
  }

  delay(150);

  IPAddress actual = WiFi.softAPIP();
  if (actual == IPAddress(0, 0, 0, 0)) {
    LOGE("net", "softAP 未拿到有效 IP，保留配置地址 %s", g_rt.apIp.toString().c_str());
  } else if (actual != g_rt.apIp) {
    LOGW("net", "softAP 实际 IP=%s，配置=%s，以实际为准",
         actual.toString().c_str(), g_rt.apIp.toString().c_str());
    g_rt.apIp = actual;
  }

  applyBandwidth();
  LOGI("net", "热点已启动 ssid=%s ip=%s", g_rt.apSsid.c_str(),
       g_rt.apIp.toString().c_str());
  return true;
}

/* NAPT 可能因为网卡重启而失效；做成幂等操作，失败后由 loop 定期重试 */
static bool ensureNapt() {
  if (g_rt.cfgSsid.length() == 0) return false;   // 没有上游时不需要 NAT
  if (naptOn) return true;

  esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (ap == nullptr) {
    LOGE("net", "找不到 AP netif，NAPT 无法启用");
    return false;
  }

  esp_err_t err = esp_netif_napt_enable(ap);
  if (err == ESP_OK) {
    naptOn = true;
    LOGI("net", "NAPT 已启用");
    return true;
  }

  LOGW("net", "NAPT 启用失败: %d (%s)，稍后重试", (int)err, esp_err_to_name(err));
  return false;
}

/* 没有上游配置：纯 AP，DNS 全劫持，连上就进配置页 */
static void startConfigMode() {
  g_rt.configMode = true;
  g_rt.wildMode = true;
  g_rt.staConnected = false;
  naptOn = false;

  WiFi.mode(WIFI_AP);
  startAp();

  LOGI("net", "模式=配置（无上游），DNS 全劫持");
}

/* 上游网段与热点网段撞车时，换一个不冲突的 AP 网段 */
static bool resolveSubnetConflict(const IPAddress &sip) {
  if (!sameSubnet24(sip, g_rt.apIp)) return false;

  IPAddress next = (sip[2] == 5) ? IPAddress(192, 168, 4, 1)
                                : IPAddress(192, 168, 5, 1);
  if (next == g_rt.apIp) return false;

  LOGW("net", "上游与热点同网段 %s，AP 改到 %s",
       sip.toString().c_str(), next.toString().c_str());
  g_rt.apIp = next;
  return true;
}

static void startGateway() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.begin(g_rt.cfgSsid.c_str(), g_rt.cfgPass.c_str());

  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && !elapsed(t0, XDF_STA_WAIT_MS)) {
    delay(100);
  }

  IPAddress sip = WiFi.localIP();
  g_rt.staConnected = (WiFi.status() == WL_CONNECTED) &&
                      (sip != IPAddress(0, 0, 0, 0));

  if (g_rt.staConnected) {
    resolveSubnetConflict(sip);
    LOGI("net", "上游已连 ip=%s gw=%s dns=%s",
         sip.toString().c_str(),
         WiFi.gatewayIP().toString().c_str(),
         WiFi.dnsIP(0).toString().c_str());
  } else {
    LOGW("net", "等待上游超时，先只开热点；后台继续重试");
  }

  esp_wifi_set_ps(WIFI_PS_NONE);   // 关省电，换吞吐和时延

  startAp();
  ensureNapt();
}

/*
 * 连接成功后的收尾：退出配置模式、恢复用户的劫持偏好、确保 NAPT。
 * 后台重连成功也必须走这里 —— 原实现只在 beginUpstream 路径调用，
 * 导致"首次超时、后来连上"时 wildMode 永远停在 true，所有域名都被劫持。
 */
static bool finishUpstream() {
  IPAddress sip = WiFi.localIP();
  if (sip == IPAddress(0, 0, 0, 0)) {
    LOGW("net", "上游状态=已连接但 IP 无效，继续等待 DHCP");
    return false;
  }

  /* 上游和 softAP 同网段：只能改 AP 网段，重启最省事 */
  if (sameSubnet24(sip, g_rt.apIp)) {
    LOGW("net", "上游与热点同网段，需重启重新规划 AP 网段");
    g_rt.staConnected = true;   // 防止 loop 反复触发本函数、不断推迟重启
    if (!g_rt.rebootPending) rebootSoon(1500);
    return false;
  }

  LOGI("net", "上游拿到 IP %s", sip.toString().c_str());

  esp_wifi_set_ps(WIFI_PS_NONE);

  if (g_rt.configMode) {
    g_rt.configMode = false;
    g_rt.wildMode = g_rt.wildCfg;   // 配置模式只是临时全劫持
    LOGI("net", "退出配置模式，DNS 恢复按探针域名劫持");
  }

  g_rt.staConnected = true;
  failCount = 0;
  nextTryAt = 0;
  naptOn = false;            // 重新确认一次，NAPT 可能随 STA 断开而失效
  ensureNapt();

  dns::cacheClear();         // 换了上游，旧缓存不能再用
  return true;
}

void gw::beginUpstream(const String &ssid, const String &pass) {
  if (ssid.length() == 0) return;

  if (g_rt.configMode) {
    WiFi.mode(WIFI_AP_STA);    // 热点保持开着，只把 STA 加上
    delay(100);
  }
  if (WiFi.status() == WL_CONNECTED) {
    WiFi.disconnect(false, false);
  }

  g_rt.staConnected = false;
  g_rt.staConnecting = true;
  g_rt.staConnectAt = millis();
  failCount = 0;
  nextTryAt = 0;
  naptOn = false;
  finishRetryAt = 0;
  dns::cacheClear();

  WiFi.begin(ssid.c_str(), pass.c_str());
  LOGI("net", "正在连上游 %s", ssid.c_str());
}

void gw::reapplyApSoon(uint32_t delayMs) {
  apReapplyPending = true;
  apReapplyAt = millis() + delayMs;
}

/* 就地换热点密码：ESP-IDF 会在 set_config 后断开已连客户端 */
void gw::reapplyAp() {
  naptOn = false;
  lastClients = -1;
  if (!startAp()) return;
  ensureNapt();
  LOGI("net", "热点密码已更新，客户端需要重连");
}

/* WiFi 事件：断连原因码是排查"连不上上游"最快的线索 */
static void onWifiEvent(arduino_event_id_t event, arduino_event_info_t info) {
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
      LOGI("wifi", "已关联上游，等待 DHCP");
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      LOGI("wifi", "上游已分配 IP: %s", WiFi.localIP().toString().c_str());
      dns::cacheClear();
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      LOGW("wifi", "上游断开 reason=%u %s",
           (unsigned)info.wifi_sta_disconnected.reason,
           logWifiReason(info.wifi_sta_disconnected.reason));
      break;
    case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
      LOGI("wifi", "客户端接入热点");
      break;
    case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED:
      LOGI("wifi", "客户端离开热点");
      break;
    default:
      break;
  }
}

void gw::start() {
  WiFi.onEvent(onWifiEvent);
  g_rt.apSsid = buildApSsid();

  if (g_rt.cfgSsid.length() == 0) {
    startConfigMode();
  } else {
    startGateway();
  }
}

void gw::loop() {
  /* 改热点密码要等 HTTP 响应先发出去，否则客户端收不到确认就被踢下线 */
  if (apReapplyPending && reached(apReapplyAt)) {
    apReapplyPending = false;
    reapplyAp();
  }

  /* 换了上游，等连接结果 */
  if (g_rt.staConnecting) {
    if (WiFi.status() == WL_CONNECTED) {
      g_rt.staConnecting = false;
      finishUpstream();
    } else if (elapsed(g_rt.staConnectAt, 20000)) {
      g_rt.staConnecting = false;
      g_rt.staConnected = false;
      LOGW("net", "连上游超时（20s），转入后台重试");
    }
    return;
  }

  if (g_rt.cfgSsid.length() == 0) {
    /* 配置模式：没有上游，不用重连 */
  } else if (WiFi.status() == WL_CONNECTED) {
    if (!g_rt.staConnected) {
      /* 已关联但 DHCP 还没给 IP 时，finishUpstream 会失败；
       * 这里限速重试，避免每 2ms 一条日志把串口/CPU 打满。 */
      if (reached(finishRetryAt)) {
        finishRetryAt = millis() + 2000UL;
        LOGI("net", "上游恢复");
        finishUpstream();
      }
    } else {
      failCount = 0;            // 连上了就把退避清零
      if (!naptOn && reached(naptRetryAt)) {
        if (!ensureNapt()) naptRetryAt = millis() + 15000;
      }

      /* 上游路由器换了 LAN 网段、又恰好和热点撞车时，连接本身不会断；
       * 只在上线瞬间检查一次不够，这里每 10 秒复查。 */
      if (reached(subnetCheckAt)) {
        subnetCheckAt = millis() + 10000UL;
        IPAddress sip = WiFi.localIP();
        if (sip != IPAddress(0, 0, 0, 0) && sameSubnet24(sip, g_rt.apIp)) {
          LOGW("net", "上游网段与热点冲突（%s），需重启重新规划", sip.toString().c_str());
          g_rt.staConnected = true;
          if (!g_rt.rebootPending) rebootSoon(1500);
        }
      }
    }
  } else {
    if (g_rt.staConnected) {
      g_rt.staConnected = false;
      failCount = 0;
      naptOn = false;
      finishRetryAt = 0;
      dns::cacheClear();
      LOGW("net", "上游断开，开始重连");
    }
    if (reached(nextTryAt)) {
      /* 前几次用 reconnect()（便宜）；连续失败说明驱动可能已放弃，重新 begin() */
      if (failCount > 0 && (failCount % 3) == 0) {
        LOGI("net", "第 %d 次重试，改用 begin() 重新发起", failCount + 1);
        WiFi.disconnect(false, false);
        WiFi.begin(g_rt.cfgSsid.c_str(), g_rt.cfgPass.c_str());
      } else {
        LOGD("net", "第 %d 次重连（reconnect）", failCount + 1);
        WiFi.reconnect();
      }

      uint8_t idx = failCount < 3 ? failCount : 3;
      uint32_t delayMs = BACKOFF_MS[idx];
      failCount++;
      nextTryAt = millis() + delayMs;
    }
  }

  /* 客户端全部断开后清空播种状态，重连时才会重新弹门户 */
  int now = WiFi.softAPgetStationNum();
  if (now != lastClients) {
    LOGI("net", "在线设备 %d 台", now);
    if (now == 0) dns::clientsReset();
    lastClients = now;
  }
}

void gw::requestReconnect() {
  failCount = 0;
  nextTryAt = 0;      // 下一轮 loop 立刻尝试
}
