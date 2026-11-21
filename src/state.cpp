#include "state.h"

#include "log.h"

Runtime g_rt;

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
