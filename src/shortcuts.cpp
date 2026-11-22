/*
 * 快捷入口表
 *
 * 一张表管两组，靠最后一个参数区分：
 *   true  = 内置入口，首页「常用」一栏展示，用户在界面上改不了
 *   false = 自定义组「我的」的出厂默认值，只在首次启动 / 恢复出厂时写进 NVS
 *
 * 之后用户在「设置 → 快捷访问」里改动的内容会写进 NVS，并一直以 NVS 为准；
 * 想让它回到这张表，只能恢复出厂（BOOT 长按 5 秒）。
 *
 * 加一行就多一个入口，改完重新编译即可。
 */

#include "shortcuts.h"

struct ShortcutDef {
  const char *name;
  const char *url;
  bool builtin;
};

static const ShortcutDef ENTRIES[] = {
    {"Solution 论坛",   "https://solution.sourcex.dpdns.org/",      false},
    {"XdFopt 论坛",     "https://xdf.yuelunovo.dpdns.org/",         false},
    {"XDF虚拟号列表",   "https://sourcexex.github.io/XDFVAScanner/", false},
    {"哔哩哔哩",        "https://m.bilibili.com/",                  true},
    {"必应",            "https://cn.bing.com/",                     true},
    {"DeepSeek",        "https://www.deepseek.com/",                true},

    /* 想让「我的」一栏出厂就带几条，把最后一位写成 false：
     * {"维基百科", "https://zh.wikipedia.org/", false},
     */
};

/* 拼成 "名称\t地址\n名称\t地址" 的紧凑格式，跟 NVS 里存的格式一致 */
static String buildRaw(bool builtin) {
  String out;
  out.reserve(256);
  for (size_t i = 0; i < sizeof(ENTRIES) / sizeof(ENTRIES[0]); i++) {
    if (ENTRIES[i].builtin != builtin) continue;
    if (out.length()) out += '\n';
    out += ENTRIES[i].name;
    out += '\t';
    out += ENTRIES[i].url;
  }
  return out;
}

String shortcutsFixedRaw() {
  return buildRaw(true);
}

String shortcutsCustomDefaultsRaw() {
  return buildRaw(false);
}
