#pragma once

#include <Arduino.h>
#include <IPAddress.h>

struct DnsStats {
  uint32_t hijack  = 0;
  uint32_t forward = 0;
  uint32_t answered = 0;
  uint32_t timeout = 0;
  uint32_t cached  = 0;
};

enum : uint8_t { ST_IDLE = 0, ST_PENDING = 1, ST_OK = 2, ST_FAIL = 3 };

struct SelfTest {
  uint8_t   state = ST_IDLE;
  String    host;
  IPAddress ip;
  uint32_t  ms = 0;
};

namespace dns {

void     start();
DnsStats stats();

/* 上游切换/断开时清空应答缓存：旧 A 记录会指向已经不可达的地址 */
void     cacheClear();

/* 客户端断开时清空播种状态，重新连入才会重新弹门户 */
void     clientsReset();

/* 客户端真的访问到了我们：结束播种，并学习探针域名 */
void     noteHttp(const IPAddress &ip, const String &host, const String &uri);

/* 异步自检：不阻塞 loop，结果用 selfTest() 轮询 */
void     selfTestStart(const String &host);
SelfTest selfTest();

String   logText();

}  // namespace dns
