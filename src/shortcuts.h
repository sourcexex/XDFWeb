#pragma once

#include <Arduino.h>

/*
 * 快捷入口表：内容都在 shortcuts.cpp，最后一个参数 true=内置、false=「我的」默认
 */
String shortcutsFixedRaw();           /* 内置组 */
String shortcutsCustomDefaultsRaw();  /* 「我的」的出厂默认（可能为空） */
