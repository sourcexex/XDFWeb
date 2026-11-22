#include "store.h"

#include <Preferences.h>

#include "config.h"
#include "shortcuts.h"
#include "state.h"
#include "util.h"

static Preferences prefs;
static const char *NS = "xdfweb";

void store::begin() {
  prefs.begin(NS, false);
}

void store::load() {
  g_rt.cfgSsid  = prefs.getString("ssid", "");
  g_rt.cfgPass  = prefs.getString("pass", "");
  g_rt.cfgExtra = normalizeExtra(prefs.getString("extra", ""));
  g_rt.wildMode = prefs.getBool("wild", false);
  g_rt.ht40     = prefs.getBool("ht40", false);

  /* 首次启动（或升级到两分类）时，把「我的」的出厂默认写进 NVS；
   * 之后一律以 NVS 为准，用户清空就是清空 */
  if (prefs.getUChar("scv", 0) < 2) {
    if (prefs.getString("sc", "").length() == 0) {
      prefs.putString("sc", shortcutsCustomDefaultsRaw());
    }
    prefs.putUChar("scv", 2);
  }
  g_rt.cfgShortcuts = prefs.getString("sc", "");

  g_rt.apPass = prefs.getString("appass", "");
  if (g_rt.apPass.length() < 8) {
    g_rt.apPass = XDF_AP_PASS;
  }
}

String store::normalizeExtra(const String &in) {
  String s = trimAscii(in);
  s.toLowerCase();
  s.replace(" ", "");
  if (s.length() > XDF_EXTRA_MAX) s = s.substring(0, XDF_EXTRA_MAX);
  return s;
}

bool store::saveUpstream(const String &ssid, const String &pass, const String &extra) {
  String s = trimAscii(ssid);

  /* 校验：宁可拒绝，也不要把垃圾写进 NVS 让设备连不上 */
  if (s.length() == 0 || s.length() > XDF_SSID_MAX) return false;
  if (pass.length() > XDF_PASS_MAX) return false;
  if (pass.length() > 0 && pass.length() < 8) return false;   // WPA2 最短 8 位

  String e = normalizeExtra(extra);

  g_rt.cfgSsid  = s;
  g_rt.cfgPass  = pass;
  g_rt.cfgExtra = e;

  prefs.putString("ssid", g_rt.cfgSsid);
  prefs.putString("pass", g_rt.cfgPass);
  prefs.putString("extra", g_rt.cfgExtra);
  return true;
}

void store::clear() {
  prefs.clear();
  g_rt.cfgSsid  = "";
  g_rt.cfgPass  = "";
  g_rt.cfgExtra = "";
  g_rt.wildMode = false;
  g_rt.ht40     = false;
  g_rt.cfgShortcuts = shortcutsCustomDefaultsRaw();
  g_rt.apPass   = XDF_AP_PASS;
}

void store::setWild(bool on) {
  g_rt.wildMode = on;
  prefs.putBool("wild", on);
}

void store::setHt40(bool on) {
  g_rt.ht40 = on;
  prefs.putBool("ht40", on);
}

bool store::addProbeHost(const String &hostIn) {
  String h = trimAscii(hostIn);
  h.toLowerCase();

  if (h.length() == 0 || h.length() > XDF_HOST_MAX) return false;
  if (h == g_rt.apIp.toString()) return false;
  if (h.indexOf(' ') >= 0) return false;

  /* 已经包含（含前缀/后缀形式）就不再写盘，避免 NVS 磨损 */
  if (g_rt.cfgExtra.indexOf(h) >= 0) return false;
  if (g_rt.cfgExtra.indexOf("." + h) >= 0) return false;
  if (g_rt.cfgExtra.indexOf(h + ",") >= 0) return false;

  if (g_rt.cfgExtra.length() + h.length() + 1 > XDF_EXTRA_MAX) return false;

  if (g_rt.cfgExtra.length()) g_rt.cfgExtra += ",";
  g_rt.cfgExtra += h;
  prefs.putString("extra", g_rt.cfgExtra);
  return true;
}

/* 输入是不受信任的文本：逐行清洗、限量、只接受 http(s)，最后统一格式再落盘 */
bool store::saveShortcuts(const String &raw) {
  String out;
  out.reserve(256);

  int pos = 0;
  uint8_t kept = 0;
  while (pos < (int)raw.length() && kept < XDF_SC_MAX) {
    int nl = raw.indexOf('\n', pos);
    if (nl < 0) nl = raw.length();

    String line = raw.substring(pos, nl);
    pos = nl + 1;
    line = trimAscii(line);
    if (line.length() == 0) continue;

    int tab = line.indexOf('\t');
    if (tab < 0) continue;

    String name = line.substring(0, tab);
    String url  = line.substring(tab + 1);
    name = trimAscii(name);
    url = trimAscii(url);

    if (name.length() == 0 || url.length() == 0) continue;
    if (url.length() > XDF_SC_URL_MAX) continue;
    if (!url.startsWith("http://") && !url.startsWith("https://")) continue;
    if (name.length() > XDF_SC_NAME_MAX) name = name.substring(0, XDF_SC_NAME_MAX);

    if (out.length()) out += '\n';
    out += name;
    out += '\t';
    out += url;
    kept++;
  }

  /* 清空是合法的（用户可能只想留内置的那几个）；但填了东西却一条都不合法要报错 */
  if (kept == 0 && trimAscii(raw).length() > 0) return false;

  g_rt.cfgShortcuts = out;
  prefs.putString("sc", out);
  return true;
}

/* 热点密码：WPA2 规定 8-63 位可打印 ASCII；改错会被挡在门外，所以校验从严 */
bool store::saveApPass(const String &pass) {
  String p = trimAscii(pass);
  if (p.length() < 8 || p.length() > 63) return false;
  for (size_t i = 0; i < p.length(); i++) {
    char c = p[i];
    if (c < 32 || c > 126) return false;
  }
  g_rt.apPass = p;
  prefs.putString("appass", p);
  return true;
}
