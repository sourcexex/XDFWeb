#include "state.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "log.h"

Runtime g_rt;

static SemaphoreHandle_t s_cfgMux = nullptr;

void stateInit() {
  if (s_cfgMux == nullptr) {
    s_cfgMux = xSemaphoreCreateMutex();
    if (s_cfgMux == nullptr) LOGE("sys", "配置锁创建失败，DNS/HTTP 并发保护已降级");
  }
}

bool cfgLock(uint32_t timeoutMs) {
  if (s_cfgMux == nullptr) return true;   // 启动早期还没有并发读者
  return xSemaphoreTake(s_cfgMux, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

void cfgUnlock() {
  if (s_cfgMux != nullptr) xSemaphoreGive(s_cfgMux);
}

void rebootSoon(uint32_t delayMs) {
  g_rt.rebootPending = true;
  g_rt.rebootAt = millis() + delayMs;
}

void rebootTick() {
  if (g_rt.rebootPending && reached(g_rt.rebootAt)) {
    LOGW("sys", "重启中…");
    Serial.flush();
    ESP.restart();
  }
}

bool inApSubnet(const IPAddress &ip) {
  return ip[0] == g_rt.apIp[0] && ip[1] == g_rt.apIp[1] && ip[2] == g_rt.apIp[2];
}
