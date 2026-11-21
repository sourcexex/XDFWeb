#include "log.h"

#include <esp_system.h>
#include <stdarg.h>

void logLine(char level, const char *tag, const char *fmt, ...) {
  char buf[192];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  Serial.printf("[%8lu] %c %-4s %s\n", (unsigned long)millis(), level, tag, buf);
}

static const char *resetText(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return "POWERON（正常上电）";
    case ESP_RST_EXT:       return "EXT（外部复位脚）";
    case ESP_RST_SW:        return "SW（软件重启）";
    case ESP_RST_PANIC:     return "PANIC（固件崩溃！）";
    case ESP_RST_INT_WDT:   return "INT_WDT（中断看门狗）";
    case ESP_RST_TASK_WDT:  return "TASK_WDT（任务看门狗）";
    case ESP_RST_WDT:       return "WDT（看门狗）";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP（深睡唤醒）";
    case ESP_RST_BROWNOUT:  return "BROWNOUT（供电不足）";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "UNKNOWN";
  }
}

void logBanner() {
  Serial.println();
  Serial.println("================== XDF Web ==================");
  Serial.printf(" 固件    : %s   编译 %s %s\n", XDF_VERSION, __DATE__, __TIME__);
  Serial.printf(" 芯片    : %s rev%d  %d 核 @%uMHz\n",
                ESP.getChipModel(), (int)ESP.getChipRevision(),
                (int)ESP.getChipCores(), (unsigned)ESP.getCpuFreqMHz());
  Serial.printf(" flash   : %u KB   堆: %u KB\n",
                (unsigned)(ESP.getFlashChipSize() / 1024),
                (unsigned)(ESP.getFreeHeap() / 1024));
  Serial.printf(" 上次复位: %s\n", resetText(esp_reset_reason()));
  Serial.println("============================================");
}

const char *logWifiReason(uint8_t r) {
  switch (r) {
    case 2:   return "AUTH_EXPIRE";
    case 3:   return "AUTH_LEAVE";
    case 4:   return "ASSOC_EXPIRE";
    case 8:   return "ASSOC_LEAVE";
    case 15:  return "4WAY_HANDSHAKE_TIMEOUT（密码错？）";
    case 16:  return "GROUP_KEY_UPDATE_TIMEOUT";
    case 17:  return "IE_IN_4WAY_DIFFERS";
    case 18:  return "GROUP_CIPHER_INVALID";
    case 20:  return "4WAY_HANDSHAKE_FAIL";
    case 23:  return "802_1X_AUTH_FAILED";
    case 200: return "BEACON_TIMEOUT（信号丢失）";
    case 201: return "NO_AP_FOUND（没扫到 / SSID 不对）";
    case 202: return "AUTH_FAIL";
    case 203: return "ASSOC_FAIL";
    case 204: return "HANDSHAKE_TIMEOUT";
    case 205: return "CONNECTION_FAIL";
    default:  return "UNKNOWN";
  }
}
