/*
 * XDFWeb — ESP32 强制门户网关
 *
 * 给受限的 Android 学习机开一个"看起来需要登录"的热点：
 * 系统自己弹出门户页，用户借这个 WebView 访问任意网站，
 * 流量走 APSTA + NAPT 转发到上游，不做 TLS 解密、不做 HTML 重写。
 *
 * 模块划分：
 *   state   — 全局运行时状态与重启调度
 *   store   — NVS 持久化与输入校验
 *   net_gateway — AP/STA/NAPT 与重连
 *   dns_server  — 探针劫持、上游转发、客户端播种
 *   web_portal  — HTTP 路由、鉴权、JSON 接口
 *   web_ui      — 静态页面
 */

#include <Arduino.h>
#include <WiFi.h>

#include "config.h"
#include "dns_server.h"
#include "latency.h"
#include "log.h"
#include "net_gateway.h"
#include "state.h"
#include "store.h"
#include "web_portal.h"

static uint32_t lowSince = 0;

/* 每 30 秒一条心跳：定位"什么时候开始不对劲"很有用 */
static void heartbeat() {
  static uint32_t next = 0;
  if (!reached(next)) return;
  next = millis() + 30000UL;

  DnsStats s = dns::stats();
  LOGI("sys", "up=%lus heap=%u min=%u sta=%d rssi=%d clients=%d dns(h=%lu f=%lu a=%lu t=%lu c=%lu)",
       (unsigned long)(millis() / 1000),
       (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
       g_rt.staConnected ? 1 : 0, g_rt.staConnected ? WiFi.RSSI() : 0,
       WiFi.softAPgetStationNum(),
       (unsigned long)s.hijack, (unsigned long)s.forward,
       (unsigned long)s.answered, (unsigned long)s.timeout, (unsigned long)s.cached);
}

/* BOOT 键长按 5 秒恢复出厂 */
static void factoryButton() {
  if (digitalRead(XDF_BOOT_PIN) == LOW) {
    if (lowSince == 0) {
      lowSince = millis();
    } else if (elapsed(lowSince, 5000)) {
      LOGW("sys", "BOOT 键长按，恢复出厂");
      store::clear();
      delay(100);
      ESP.restart();
    }
  } else {
    lowSince = 0;
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  logBanner();

  g_rt.bootMs = millis();
  pinMode(XDF_BOOT_PIN, INPUT_PULLUP);

  store::begin();
  store::load();

  LOGI("cfg", "上游=%s 额外域名=%uB 快捷入口=%uB 热点密码=%u 位 wild=%d ht40=%d",
       g_rt.cfgSsid.length() ? g_rt.cfgSsid.c_str() : "(未配置)",
       (unsigned)g_rt.cfgExtra.length(), (unsigned)g_rt.cfgShortcuts.length(),
       (unsigned)g_rt.apPass.length(), (int)g_rt.wildMode, (int)g_rt.ht40);

  WiFi.persistent(false);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(false);  // 重连由 gw::loop 统一调度，避免和驱动抢
  WiFi.setScanTimeout(8000);   // 扫描卡住时最多阻塞 8 秒，别让 Web 服务僵死

  gw::start();
  dns::start();
  lat::start();
  web::start();

  LOGI("sys", "热点=%s 密码长度=%u 门户=http://%s/ 堆=%u",
       g_rt.apSsid.c_str(), (unsigned)g_rt.apPass.length(),
       g_rt.apIp.toString().c_str(), (unsigned)ESP.getFreeHeap());
  LOGI("sys", "就绪");
}

void loop() {
  web::loop();
  gw::loop();
  factoryButton();
  rebootTick();
  heartbeat();
  delay(2);
}
