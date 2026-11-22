/*
 * 默认快捷入口
 *
 * 这是唯一需要改的地方：加一行就多一个入口，删一行就少一个。
 * 用户在高级页改过之后会存进 NVS，不再用这张表；恢复出厂才会回来。
 */

#include "shortcuts.h"

struct ShortcutDef {
  const char *name;
  const char *url;
};

static const ShortcutDef DEFAULTS[] = {
    {"Solution 论坛", "https://solution.sourcex.dpdns.org/"},
    {"XdFopt 论坛", "https://xdf.yuelunovo.dpdns.org/"},
    {"XDF虚拟号列表", "https://sourcexex.github.io/XDFVAScanner/"},
    {"哔哩哔哩", "https://m.bilibili.com/"},
    {"必应", "https://cn.bing.com/"},
    {"DeepSeek", "https://www.deepseek.com/"}
};

static const uint8_t DEFAULT_COUNT = sizeof(DEFAULTS) / sizeof(DEFAULTS[0]);

/* 拼成 "名称\t地址\n名称\t地址" 的紧凑格式，跟 NVS 里存的格式一致 */
String shortcutsFixedRaw() {
  String out;
  out.reserve(256);
  for (uint8_t i = 0; i < DEFAULT_COUNT; i++) {
    if (i) out += '\n';
    out += DEFAULTS[i].name;
    out += '\t';
    out += DEFAULTS[i].url;
  }
  return out;
}
