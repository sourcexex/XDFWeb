#pragma once

#include <Arduino.h>
#include <IPAddress.h>

/* 全局运行时状态：唯一实例，各模块通过 g_rt 读写 */
struct Runtime {
  IPAddress apIp{192, 168, 4, 1};
  String    apSsid;
  String    apPass;         // 热点密码，可改，存 NVS
  String    cfgSsid;
  String    cfgPass;
  String    cfgExtra;       // 由 cfgLock() 保护：DNS 任务会并发读取
  String    cfgShortcuts;   // "名称\t地址\n..." 格式的快捷入口
  bool      wildCfg      = false;   // 用户持久化的全局劫持偏好
  volatile bool wildMode = false;   // 当前生效值（配置模式会临时强制打开）
  volatile bool staConnected = false;
  volatile bool staConnecting = false;    // 正在切换到新的上游
  uint32_t  staConnectAt  = 0;
  volatile bool configMode = false;
  bool      ht40         = false;   // 40MHz 频宽（实验性，需重启）
  uint32_t  bootMs       = 0;
  volatile bool rebootPending = false;
  uint32_t  rebootAt      = 0;
};

extern Runtime g_rt;

/*
 * 配置字符串的跨任务锁。
 *
 * cfgExtra 会被 DNS 任务（core 0）读取、被 HTTP 任务（core 1）追加，
 * String 扩容时指针会变；不加锁就是实打实的 use-after-free / 堆破坏。
 * 锁只保护字符串读写，不保护 NVS 写盘（写盘在锁外做，避免阻塞 DNS）。
 */
void stateInit();
bool cfgLock(uint32_t timeoutMs = 100);
void cfgUnlock();

/* millis() 回绕安全的时间判断 */
static inline bool reached(uint32_t deadline) {
  return (int32_t)(millis() - deadline) >= 0;
}

static inline bool elapsed(uint32_t since, uint32_t span) {
  return (int32_t)(millis() - since) >= (int32_t)span;
}

/* 安排一次重启，用于保存配置/恢复出厂之后 */
void rebootSoon(uint32_t delayMs);
void rebootTick();

/* 只接受本热点网段的客户端：避免 DNS/HTTP 被上游局域网当成公共服务器 */
bool inApSubnet(const IPAddress &ip);
