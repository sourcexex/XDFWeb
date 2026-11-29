#include "store.h"

#include <Preferences.h>

#include "config.h"
#include "log.h"
#include "shortcuts.h"
#include "state.h"
#include "util.h"

static Preferences prefs;
static const char *NS = "xdfweb";
static bool s_ready = false;

/* ---------------- 输入校验 ---------------- */

static bool allPrintableAscii(const String &s) {
  for (size_t i = 0; i < s.length(); i++) {
    uint8_t c = (uint8_t)s[i];
    if (c < 0x20 || c > 0x7E) return false;
  }
  return true;
}

static bool validSsid(const String &s) {
  if (s.length() == 0 || s.length() > XDF_SSID_MAX) return false;
  for (size_t i = 0; i < s.length(); i++) {
    uint8_t c = (uint8_t)s[i];
    if (c < 0x20 || c == 0x7F) return false;   // 控制字符会破坏日志/NVS
  }
  return true;
}

/* 热点密码：WPA2 规定 8-63 位可打印 ASCII */
static bool validApPass(const String &p) {
  return p.length() >= 8 && p.length() <= 63 && allPrintableAscii(p);
}

/* 上游密码：开放网络为空；否则 8-63 位可打印字符，或 64 位十六进制 PSK */
static bool validStaPass(const String &p) {
  if (p.length() == 0) return true;
  if (p.length() == 64) {
    for (size_t i = 0; i < p.length(); i++) {
      char c = p[i];
      if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
            (c >= 'A' && c <= 'F'))) {
        return false;
      }
    }
    return true;
  }
  return p.length() >= 8 && p.length() <= 63 && allPrintableAscii(p);
}

/* 上游三项写成一条 blob，putString 一次成功/失败，掉电不会新旧混搭 */
static String makeUpstreamBlob(const String &ssid, const String &pass,
                               const String &extra) {
  String b;
  b.reserve(ssid.length() + pass.length() + extra.length() + 3);
  b += ssid;
  b += '\t';
  b += pass;
  b += '\t';
  b += extra;
  return b;
}

/* ---------------- 生命周期 ---------------- */

void store::begin() {
  stateInit();
  s_ready = prefs.begin(NS, false);
  if (!s_ready) LOGE("store", "NVS 打开失败，本次配置不会持久化");
}

void store::load() {
  String ssid, pass, extra;
  String sc;
  String apPass;
  bool wild = false, ht40 = false;

  if (s_ready) {
    /* 新格式：ssid\tpass\textra。没有就回退旧键并迁移。 */
    String blob = prefs.getString("up", "");
    if (blob.length()) {
      int t1 = blob.indexOf('\t');
      if (t1 >= 0) {
        ssid = blob.substring(0, t1);
        int t2 = blob.indexOf('\t', t1 + 1);
        if (t2 >= 0) {
          pass  = blob.substring(t1 + 1, t2);
          extra = blob.substring(t2 + 1);
        } else {
          pass = blob.substring(t1 + 1);
        }
      }
    }

    if (!blob.length() || !validSsid(ssid) || !validStaPass(pass)) {
      String oldSsid  = prefs.getString("ssid", "");
      String oldPass  = prefs.getString("pass", "");
      String oldExtra = prefs.getString("extra", "");
      if (validSsid(oldSsid) && validStaPass(oldPass)) {
        ssid = oldSsid;
        pass = oldPass;
        extra = oldExtra;
        String migrated = makeUpstreamBlob(ssid, pass, normalizeExtra(extra));
        if (prefs.putString("up", migrated) != migrated.length()) {
          LOGW("store", "迁移上游配置到新格式失败");
        }
      }
    }

    /* 不再信任 NVS 里的旧值：旧固件允许 64 位非 hex 密码 */
    if (!validSsid(ssid) || !validStaPass(pass)) {
      if (ssid.length() || pass.length()) {
        LOGW("store", "已存上游配置校验失败，按未配置处理");
      }
      ssid = "";
      pass = "";
      extra = "";
    }

    wild = prefs.getBool("wild", false);
    ht40 = prefs.getBool("ht40", false);

    /* 首次启动（或升级到两分类）时，把「我的」的出厂默认写进 NVS；
     * 之后一律以 NVS 为准，用户清空就是清空 */
    if (prefs.getUChar("scv", 0) < 2) {
      if (prefs.getString("sc", "").length() == 0) {
        String def = shortcutsCustomDefaultsRaw();
        if (prefs.putString("sc", def) != def.length()) {
          LOGW("store", "写入快捷入口默认值失败");
        }
      }
      prefs.putUChar("scv", 2);
    }
    sc = prefs.getString("sc", "");

    apPass = prefs.getString("appass", "");
  } else {
    sc = shortcutsCustomDefaultsRaw();
  }

  if (!validApPass(apPass)) apPass = XDF_AP_PASS;

  extra = normalizeExtra(extra);

  if (cfgLock()) {
    g_rt.cfgSsid      = ssid;
    g_rt.cfgPass      = pass;
    g_rt.cfgExtra     = extra;
    g_rt.cfgShortcuts = sc;
    g_rt.wildCfg      = wild;
    g_rt.wildMode     = wild;
    g_rt.ht40         = ht40;
    g_rt.apPass       = apPass;
    cfgUnlock();
  } else {
    LOGE("store", "读取配置时无法取得锁");
  }

  LOGI("store", "配置已加载：ssid=%s extra=%uB sc=%uB wild=%d ht40=%d",
       ssid.length() ? ssid.c_str() : "(未配置)",
       (unsigned)extra.length(), (unsigned)sc.length(), (int)wild, (int)ht40);
}

/* ---------------- 写入 ---------------- */

String store::normalizeExtra(const String &in) {
  String out;
  out.reserve(in.length() < XDF_EXTRA_MAX ? in.length() : XDF_EXTRA_MAX);

  int s = 0, n = (int)in.length();
  while (s < n) {
    int c = in.indexOf(',', s);
    if (c < 0) c = n;
    String d = normalizeHost(in.substring(s, c));
    if (d.length() && !hostListContains(out, d)) {
      if (out.length() + d.length() + 1 > XDF_EXTRA_MAX) break;
      if (out.length()) out += ',';
      out += d;
    }
    s = c + 1;
  }
  return out;
}

bool store::saveUpstream(const String &ssid, const String &pass, const String &extra) {
  String s = trimAscii(ssid);

  /* 校验：宁可拒绝，也不要把垃圾写进 NVS 让设备连不上 */
  if (!validSsid(s)) return false;
  if (!validStaPass(pass)) return false;

  String e = normalizeExtra(extra);

  if (s_ready) {
    String blob = makeUpstreamBlob(s, pass, e);
    if (prefs.putString("up", blob) != blob.length()) {
      LOGE("store", "写入上游配置失败（NVS 满？）");
      return false;
    }
  }

  if (!cfgLock(200)) {
    LOGE("store", "保存上游时无法取得配置锁");
    return false;
  }
  g_rt.cfgSsid  = s;
  g_rt.cfgPass  = pass;
  g_rt.cfgExtra = e;
  cfgUnlock();
  return true;
}

void store::clear() {
  if (s_ready && !prefs.clear()) {
    LOGW("store", "NVS 清空失败");
  }

  if (cfgLock()) {
    g_rt.cfgSsid      = "";
    g_rt.cfgPass      = "";
    g_rt.cfgExtra     = "";
    g_rt.cfgShortcuts = shortcutsCustomDefaultsRaw();
    g_rt.wildCfg      = false;
    g_rt.wildMode     = false;
    g_rt.ht40         = false;
    g_rt.apPass       = XDF_AP_PASS;
    cfgUnlock();
  } else {
    LOGE("store", "恢复出厂时无法取得配置锁");
  }
}

void store::setWild(bool on) {
  g_rt.wildCfg = on;
  if (!g_rt.configMode) g_rt.wildMode = on;
  if (s_ready && !prefs.putBool("wild", on)) LOGW("store", "写入 wild 失败");
}

void store::setHt40(bool on) {
  g_rt.ht40 = on;
  if (s_ready && !prefs.putBool("ht40", on)) LOGW("store", "写入 ht40 失败");
}

bool store::addProbeHost(const String &hostIn) {
  String h = normalizeHost(hostIn);
  if (h.length() == 0) return false;
  if (h == g_rt.apIp.toString()) return false;

  if (!cfgLock(200)) {
    LOGW("store", "学习探针域名时无法取得配置锁");
    return false;
  }

  /* 已经包含（含父域形式）就不再写盘，避免 NVS 磨损 */
  if (hostListMatches(g_rt.cfgExtra, h)) {
    cfgUnlock();
    return false;
  }
  if (g_rt.cfgExtra.length() + h.length() + 1 > XDF_EXTRA_MAX) {
    cfgUnlock();
    return false;
  }

  String before = g_rt.cfgExtra;
  if (g_rt.cfgExtra.length()) g_rt.cfgExtra += ',';
  g_rt.cfgExtra += h;
  String snapshot = g_rt.cfgExtra;
  String ssid = g_rt.cfgSsid;
  String pass = g_rt.cfgPass;
  cfgUnlock();

  /* 学习结果必须写进上游 blob（"up"）：load() 只认这个键，
   * 以前单独写 "extra" 键，重启后学习列表就丢了。
   * 还没配上游时（ssid 为空）没有可写的 blob，只留在内存里。 */
  String blob = makeUpstreamBlob(ssid, pass, snapshot);
  if (s_ready && ssid.length() > 0 &&
      prefs.putString("up", blob) != blob.length()) {
    /* 写盘失败就回滚内存，避免"界面有、重启没了" */
    if (cfgLock(200)) {
      g_rt.cfgExtra = before;
      cfgUnlock();
    }
    LOGW("store", "写入探针域名失败（NVS 满？）");
    return false;
  }
  return true;
}

/* 输入是不受信任的文本：逐行清洗、限量、只接受 http(s)，最后统一格式再落盘 */
bool store::saveShortcuts(const String &raw) {
  String out;
  out.reserve(1400);

  int pos = 0;
  uint16_t kept = 0, validCount = 0;
  bool bad = false;

  while (pos < (int)raw.length()) {
    int nl = raw.indexOf('\n', pos);
    if (nl < 0) nl = raw.length();

    String line = raw.substring(pos, nl);
    pos = nl + 1;
    line = trimAscii(line);
    if (line.length() == 0) continue;

    int tab = line.indexOf('\t');
    if (tab < 0) { bad = true; continue; }

    String name = trimAscii(line.substring(0, tab));
    String url  = trimAscii(line.substring(tab + 1));

    if (name.length() == 0 || url.length() == 0) continue;
    validCount++;
    if (validCount > XDF_SC_MAX) { bad = true; continue; }

    if (url.length() > XDF_SC_URL_MAX) { bad = true; continue; }
    if (!url.startsWith("http://") && !url.startsWith("https://")) { bad = true; continue; }

    bool urlBad = false;
    for (size_t i = 0; i < url.length(); i++) {
      uint8_t c = (uint8_t)url[i];
      if (c < 0x21 || c == 0x7F) { urlBad = true; break; }   // 空白/控制字符
    }
    if (urlBad) { bad = true; continue; }

    name = truncateUtf8(name, XDF_SC_NAME_MAX);
    if (name.length() == 0) { bad = true; continue; }

    if (out.length()) out += '\n';
    out += name;
    out += '\t';
    out += url;
    kept++;
  }

  /* 填了东西却一条都不合法，或者有被丢弃的条目：报错而不是静默丢 */
  if (bad) return false;
  if (kept == 0 && trimAscii(raw).length() > 0) return false;

  if (s_ready && prefs.putString("sc", out) != out.length()) {
    LOGW("store", "写入快捷入口失败（NVS 满？）");
    return false;
  }

  g_rt.cfgShortcuts = out;
  return true;
}

/* 热点密码：改错会被挡在门外，所以校验从严；不要 trim，空格也是密码的一部分 */
bool store::saveApPass(const String &pass) {
  const String &p = pass;
  if (!validApPass(p)) return false;

  if (s_ready && prefs.putString("appass", p) != p.length()) {
    LOGE("store", "写入热点密码失败（NVS 满？）");
    return false;
  }

  g_rt.apPass = p;
  return true;
}
