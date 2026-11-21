#pragma once

#include <Arduino.h>

/* NVS 持久化：上游凭据、额外探针域名、调试开关 */
namespace store {

void   begin();
void   load();

/* 校验长度后写入；返回 false 表示输入非法，不落盘 */
bool   saveUpstream(const String &ssid, const String &pass, const String &extra);

void   clear();
void   setWild(bool on);
void   setHt40(bool on);

/* 自动学习到的探针域名：去重、限长、写盘 */
bool   addProbeHost(const String &host);

/* 规范化域名列表：小写、去空格、截断 */
String normalizeExtra(const String &in);

}  // namespace store
