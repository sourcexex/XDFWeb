#pragma once

#include <Arduino.h>

/* 网络层：AP + STA + NAPT，以及上游掉线重连 */
namespace gw {
void start();
void loop();

/* 不重启就切换到新的上游：成功后在 loop 里落到 finishUpstream */
void beginUpstream(const String &ssid, const String &pass);
}  // namespace gw
