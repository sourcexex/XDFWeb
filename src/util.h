#pragma once

#include <Arduino.h>

/*
 * 只裁剪 ASCII 空白（空格、制表、换行等 0x00-0x20）。
 *
 * 不要用 String::trim()：它内部对每个 char 调 isspace()，而 UTF-8 的中文
 * 首字节是 0xE4-0xE9（char 为负），传进 isspace() 是未定义行为，实测会把
 * 首字节吃掉 —— 于是"哔哩哔哩"变成半截，网页上就是乱码。
 */
static inline String trimAscii(const String &in) {
  int start = 0;
  int end = (int)in.length();
  while (start < end && (uint8_t)in[start] <= 0x20) start++;
  while (end > start && (uint8_t)in[end - 1] <= 0x20) end--;
  if (start == 0 && end == (int)in.length()) return in;
  return in.substring(start, end);
}
