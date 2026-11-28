#pragma once

/* 全局常量：集中放这里，避免散落在各个模块 */

#define XDF_VERSION       "0.8.0"
#define XDF_AP_PREFIX     "XDF-Web"
#define XDF_AP_PASS       "xdfweb123"   /* 出厂默认热点密码，用户可在设置里改 */

/* BOOT 键：经典 ESP32 与 ESP32-S3-DevKitC 都是 GPIO0 */
#ifndef XDF_BOOT_PIN
#define XDF_BOOT_PIN      0
#endif

/* 串口日志级别：0=关 1=错误 2=警告 3=信息 4=调试（排障时调到 4 能看到每条请求/查询） */
#define XDF_LOG_LEVEL     3

/* 时间（毫秒） */
#define XDF_STA_WAIT_MS   8000UL
#define XDF_SEED_MS       20000UL
#define XDF_REBOOT_DELAY  1200UL

/* 容量 */
#define XDF_AP_MAX_CONN   4
#define XDF_DNS_LOG_MAX   40
#define XDF_HTTP_LOG_MAX  24
#define XDF_CLIENT_MAX    6
#define XDF_SEED_MAX_Q    8
#define XDF_PEND_MAX      10
#define XDF_DNS_BUF       2048
#define XDF_SPEED_CHUNK   8192

/* 性能 */
#define XDF_DNS_CACHE_MAX 24
#define XDF_DNS_CACHE_TTL 120000UL

/* 配置长度上限（同时也是输入校验的上限） */
#define XDF_SSID_MAX      32
#define XDF_PASS_MAX      64
#define XDF_EXTRA_MAX     192
#define XDF_HOST_MAX      96
#define XDF_DNS_NAME_MAX  256   /* DNS 名字缓冲区（含 NUL），覆盖 RFC 允许的 253 字节 */

/* 快捷入口：默认值在 shortcuts.cpp，用户改过的存在 NVS */
#define XDF_SC_MAX        8
#define XDF_SC_NAME_MAX   32
#define XDF_SC_URL_MAX    128

/* WiFi 扫描：同名 SSID 去重后的上限 */
#define XDF_SCAN_MAX      40
