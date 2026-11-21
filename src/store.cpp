#include "store.h"

#include <Preferences.h>

#include "config.h"
#include "state.h"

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
}

String store::normalizeExtra(const String &in) {
  String s = in;
  s.trim();
  s.toLowerCase();
  s.replace(" ", "");
  if (s.length() > XDF_EXTRA_MAX) s = s.substring(0, XDF_EXTRA_MAX);
  return s;
}

bool store::saveUpstream(const String &ssid, const String &pass, const String &extra) {
  String s = ssid;
  s.trim();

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
  String h = hostIn;
  h.trim();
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
