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
#include "net_gateway.h"
#include "state.h"
#include "store.h"
#include "web_portal.h"

static uint32_t lowSince = 0;

/* BOOT 键长按 5 秒恢复出厂 */
static void factoryButton() {
  if (digitalRead(0) == LOW) {
    if (lowSince == 0) {
      lowSince = millis();
    } else if (elapsed(lowSince, 5000)) {
      Serial.println("[SYS] factory reset by button");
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
  Serial.printf("\n\n== XDFWeb %s ==\n", XDF_VERSION);

  g_rt.bootMs = millis();
  pinMode(0, INPUT_PULLUP);

  store::begin();
  store::load();

  WiFi.persistent(false);
  WiFi.setSleep(false);

  gw::start();
  dns::start();
  web::start();

  Serial.printf("[SYS] AP  : %s / %s\n", g_rt.apSsid.c_str(), g_rt.apPass.c_str());
  Serial.printf("[SYS] URL : http://%s/\n", g_rt.apIp.toString().c_str());
  Serial.printf("[SYS] heap: %u\n", (unsigned)ESP.getFreeHeap());
}

void loop() {
  web::loop();
  gw::loop();
  factoryButton();
  rebootTick();
  delay(2);
}
