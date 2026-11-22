#include "net_gateway.h"

#include <WiFi.h>
#include <esp_err.h>
#include <esp_netif.h>
#include <esp_wifi.h>

#include "config.h"
#include "log.h"
#include "dns_server.h"
#include "state.h"
#include "store.h"

static int      lastClients = -1;
static uint8_t  failCount = 0;
static uint32_t nextTryAt = 0;

/* 断线重连退避：5s → 10s → 20s → 30s（封顶），连上即清零 */
static const uint32_t BACKOFF_MS[] = {5000, 10000, 20000, 30000};

static String buildApSsid() {
  uint64_t mac = ESP.getEfuseMac();
  char sfx[8];
  snprintf(sfx, sizeof(sfx), "%04X", (unsigned)((mac >> 32) & 0xFFFF));
  return String(XDF_AP_PREFIX) + "-" + sfx;
}

/* 40MHz 只影响"网关↔设备"这段空口；能不能真跑 40M 还取决于对端。
 * 实验性开关，出错可以长按 BOOT 恢复出厂。 */
static void applyBandwidth() {
  if (!g_rt.ht40) return;
  esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT40);
  if (g_rt.cfgSsid.length() > 0) {
    esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT40);
  }
  LOGI("net", "频宽设为 HT40");
}

/* 没有上游配置：纯 AP，DNS 全劫持，连上就进配置页 */
static void startConfigMode() {
  g_rt.configMode = true;
  g_rt.wildMode = true;

  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(g_rt.apIp, g_rt.apIp, IPAddress(255, 255, 255, 0));
  WiFi.softAP(g_rt.apSsid.c_str(), g_rt.apPass.c_str(), 6, false, XDF_AP_MAX_CONN);
  delay(150);
  g_rt.apIp = WiFi.softAPIP();
  applyBandwidth();

  LOGI("net", "模式=配置（无上游），DNS 全劫持");
}

static void startGateway() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.begin(g_rt.cfgSsid.c_str(), g_rt.cfgPass.c_str());

  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && !elapsed(t0, XDF_STA_WAIT_MS)) {
    delay(100);
  }
  g_rt.staConnected = (WiFi.status() == WL_CONNECTED);

  if (g_rt.staConnected) {
    IPAddress sip = WiFi.localIP();
    /* 上游也在 192.168.4.x 时换子网，避免和 softAP 默认网段撞车 */
    if (sip[0] == 192 && sip[1] == 168 && sip[2] == 4) {
      g_rt.apIp = IPAddress(192, 168, 5, 1);
      LOGW("net", "上游与热点同网段，AP 改到 192.168.5.1");
    }
    LOGI("net", "上游已连 ip=%s gw=%s dns=%s",
         sip.toString().c_str(),
         WiFi.gatewayIP().toString().c_str(),
         WiFi.dnsIP(0).toString().c_str());
  } else {
    LOGW("net", "等待上游超时，先只开热点");
  }

  esp_wifi_set_ps(WIFI_PS_NONE);   // 关省电，换吞吐和时延

  WiFi.softAPConfig(g_rt.apIp, g_rt.apIp, IPAddress(255, 255, 255, 0));
  WiFi.softAP(g_rt.apSsid.c_str(), g_rt.apPass.c_str(), 6, false, XDF_AP_MAX_CONN);
  delay(150);
  g_rt.apIp = WiFi.softAPIP();
  applyBandwidth();

  esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (ap == nullptr) {
    LOGE("net", "找不到 AP netif，NAPT 无法启用");
    return;
  }
  esp_err_t err = esp_netif_napt_enable(ap);
  if (err == ESP_OK) LOGI("net", "NAPT 已启用"); else LOGE("net", "NAPT 启用失败: %d (%s)", (int)err, esp_err_to_name(err));
}

/* 连接成功后的收尾：从配置模式转成网关模式，开 NAPT，关掉全劫持 */
static void finishUpstream() {
  IPAddress sip = WiFi.localIP();
  LOGI("net", "上游拿到 IP %s", sip.toString().c_str());

  /* 上游和 softAP 同网段：只能改 AP 网段，重启最省事 */
  if (sip[0] == 192 && sip[1] == 168 && sip[2] == g_rt.apIp[2]) {
    LOGW("net", "上游与热点同网段，需重启重新规划 AP 网段");
    rebootSoon(1500);
    return;
  }

  esp_wifi_set_ps(WIFI_PS_NONE);

  if (g_rt.configMode) {
    esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (ap != nullptr) {
      esp_err_t err = esp_netif_napt_enable(ap);
      if (err == ESP_OK) LOGI("net", "NAPT 已启用"); else LOGE("net", "NAPT 启用失败 %d", (int)err);
    }
    g_rt.configMode = false;
    g_rt.wildMode = false;     // 配置模式的全局劫持必须关掉
  }

  g_rt.staConnected = true;
  failCount = 0;
  nextTryAt = 0;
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

  WiFi.begin(ssid.c_str(), pass.c_str());
  g_rt.staConnecting = true;
  g_rt.staConnectAt = millis();
  failCount = 0;
  nextTryAt = 0;
  LOGI("net", "正在连上游 %s", ssid.c_str());
}

/* 就地换热点密码：ESP-IDF 会在 set_config 后断开已连客户端 */
void gw::reapplyAp() {
  WiFi.softAP(g_rt.apSsid.c_str(), g_rt.apPass.c_str(), 6, false, XDF_AP_MAX_CONN);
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
  /* 换了上游，等连接结果 */
  if (g_rt.staConnecting) {
    if (WiFi.status() == WL_CONNECTED) {
      g_rt.staConnecting = false;
      finishUpstream();
    } else if (elapsed(g_rt.staConnectAt, 20000)) {
      g_rt.staConnecting = false;
      LOGW("net", "连上游超时（20s），转入后台重试");
    }
    return;
  }

  if (g_rt.cfgSsid.length() == 0) {
    /* 配置模式：没有上游，不用重连 */
  } else if (WiFi.status() == WL_CONNECTED) {
    if (!g_rt.staConnected) {
      g_rt.staConnected = true;
      LOGI("net", "上游恢复");
    }
    failCount = 0;            // 连上了就把退避清零
  } else {
    if (g_rt.staConnected) {
      g_rt.staConnected = false;
      failCount = 0;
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
