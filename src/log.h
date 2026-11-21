#pragma once

#include <Arduino.h>

#include "config.h"

/*
 * 统一串口日志
 *
 * 级别由 config.h 的 XDF_LOG_LEVEL 控制：0=关 1=错误 2=警告 3=信息 4=调试
 * 格式：[   12345] I net  message
 *        ↑millis   ↑级别 ↑tag
 */

void logLine(char level, const char *tag, const char *fmt, ...);

/* 启动横幅：版本、芯片、flash、堆、上一次复位原因 */
void logBanner();

/* WiFi 断连原因码转文字，方便判断是密码错还是信号差 */
const char *logWifiReason(uint8_t reason);

#if XDF_LOG_LEVEL >= 1
#define LOGE(tag, ...) logLine('E', tag, __VA_ARGS__)
#else
#define LOGE(tag, ...) do {} while (0)
#endif

#if XDF_LOG_LEVEL >= 2
#define LOGW(tag, ...) logLine('W', tag, __VA_ARGS__)
#else
#define LOGW(tag, ...) do {} while (0)
#endif

#if XDF_LOG_LEVEL >= 3
#define LOGI(tag, ...) logLine('I', tag, __VA_ARGS__)
#else
#define LOGI(tag, ...) do {} while (0)
#endif

#if XDF_LOG_LEVEL >= 4
#define LOGD(tag, ...) logLine('D', tag, __VA_ARGS__)
#else
#define LOGD(tag, ...) do {} while (0)
#endif
