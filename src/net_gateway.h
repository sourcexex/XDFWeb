#pragma once

#include <Arduino.h>

/* 网络层：AP + STA + NAPT，以及上游掉线重连 */
namespace gw {
void start();
void loop();

/* 不重启就切换到新的上游：成功后在 loop 里落到 finishUpstream */
void beginUpstream(const String &ssid, const String &pass);

/* 改完热点密码后重新下发配置（已连接的客户端会掉线） */
void reapplyAp();

/* 延迟下发：让 HTTP 响应先发出去，再踢客户端 */
void reapplyApSoon(uint32_t delayMs);

/* 立刻尝试重连上游（跳过退避等待），扫描后上游掉线时用 */
void requestReconnect();
}  // namespace gw
