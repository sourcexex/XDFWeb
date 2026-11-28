#pragma once

#include <Arduino.h>

#include "config.h"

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

/* 只对 ASCII 字母做小写；不要对 UTF-8 字节调 tolower()（负 char 是 UB） */
static inline void asciiLowerInPlace(String &s) {
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c >= 'A' && c <= 'Z') s[i] = (char)(c + ('a' - 'A'));
  }
}

/*
 * 按字节上限截断，但不切断 UTF-8 多字节字符。
 * 用于快捷入口名称（中文名按 3 字节/字计算）。
 */
static inline String truncateUtf8(const String &in, size_t maxBytes) {
  if (in.length() <= maxBytes) return in;
  size_t n = maxBytes;
  while (n > 0 && ((uint8_t)in[n] & 0xC0) == 0x80) n--;
  return in.substring(0, n);
}

/*
 * 域名归一化：小写、去首尾空白和末尾点，并拒绝空标签 / 非法字符。
 * 返回空串表示这不是一个可用的主机名。
 */
static inline String normalizeHost(const String &in) {
  String h = trimAscii(in);
  asciiLowerInPlace(h);
  while (h.length() && h[h.length() - 1] == '.') h = h.substring(0, h.length() - 1);

  if (h.length() == 0 || h.length() > XDF_HOST_MAX) return String();
  if (h.indexOf("..") >= 0) return String();
  if (h.indexOf('.') < 0) return String();   // 探针域名应为 FQDN，避免把 "com" 加进劫持列表

  for (size_t i = 0; i < h.length(); i++) {
    char c = h[i];
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
        c == '.' || c == '_') {
      continue;
    }
    return String();
  }

  if (h[0] == '.' || h[0] == '-' || h[h.length() - 1] == '-') return String();
  return h;
}

/* 主机名精确匹配，或匹配其父域：a.example.com 命中 example.com */
static inline bool hostMatches(const String &host, const char *pat) {
  size_t n = strlen(pat);
  if (n == 0 || host.length() < n) return false;
  size_t off = host.length() - n;
  if (off > 0 && host[off - 1] != '.') return false;
  return memcmp(host.c_str() + off, pat, n) == 0;
}

static inline bool hostMatches(const String &host, const String &pat) {
  return hostMatches(host, pat.c_str());
}

/* 逗号分隔列表中是否有与 host 完全相同的项 */
static inline bool hostListContains(const String &list, const String &host) {
  int s = 0, n = (int)list.length();
  while (s < n) {
    int c = list.indexOf(',', s);
    if (c < 0) c = n;
    if (c > s && list.substring(s, c) == host) return true;
    s = c + 1;
  }
  return false;
}

/* 逗号分隔列表中是否有项能覆盖 host（相同或父域） */
static inline bool hostListMatches(const String &list, const String &host) {
  int s = 0, n = (int)list.length();
  while (s < n) {
    int c = list.indexOf(',', s);
    if (c < 0) c = n;
    if (c > s && hostMatches(host, list.substring(s, c))) return true;
    s = c + 1;
  }
  return false;
}
