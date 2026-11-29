#pragma once

#include <Arduino.h>

/*
 * 上游延迟测试。
 *
 * 在独立任务里做 TCP connect 往返，结果由 HTTP 接口轮询；
 * 不阻塞 WebServer/DNS 任务。优先测上游 DNS 的 53/TCP，
 * 失败再试网关 80 和公共地址 443。
 */
namespace lat {

enum : uint8_t {
  LAT_IDLE    = 0,
  LAT_RUNNING = 1,
  LAT_DONE    = 2,
  LAT_FAILED  = 3,
};

struct Result {
  uint8_t  state     = LAT_IDLE;
  char     target[48] = {0};   // "ip:port" 或错误说明
  uint16_t port      = 0;
  uint8_t  samples   = 0;      // 成功样本数
  uint8_t  attempts  = 0;      // 实际尝试次数
  float    minMs     = 0;
  float    avgMs     = 0;
  float    maxMs     = 0;
  float    jitterMs  = 0;
};

void   start();
void   beginTest();
Result result();

}  // namespace lat
