/*
 * 极简 WiFi 门户 v2 —— 完全重写版
 * =============================================================
 * 环境：Arduino-ESP32 Core 3.x（IDF 5.5；用到 esp_wifi_internal_reg_rxcb / tx）
 *
 * ★ 架构（v3，L2 透明桥 + MAC-NAT，彻底绕开软件 NAPT）：
 *   经典 ESP32 单射频做 AP_STA + 软件 NAPT，每个包都要过两遍 WiFi + 完整 IP/conntrack
 *   转发，延迟抖动和偶发断连是架构天花板，调 DNS/功率/信道无法根治。
 *   本版把数据面下沉到 L2：STA 只保持与上级路由器的链路，客户端 IP/网关/出口全部来自
 *   上级 DHCP；ESP32 在上级同网段占一个管理 IP（网关段 .254）跑门户和 DNS 拦截，
 *   放行后的包只在 L2 层改写 MAC 从 STA 发出 / 从 AP 送回，不进 IP 层、不做 NAPT。
 *   即「名义上网络从 ESP32 过，实际流量直奔上级」。
 *   ■ 双态：STA 未连 = 配网态(192.168.4.1 + AP DHCP + socket DNS，保证能配网)；
 *           STA 已连 = 桥接态(停 AP DHCP + 同网段门户 IP + IDF rxcb L2 转发)。
 *   ■ 串口 APCH=auto/fixed 可调 AP 信道策略；旧 NAPT 版备份在 esp32_mini_portal_napt_backup.ino。
 *
 * 参考文档（早期版本依据）：
 *  - ESP32 Captive Portal + AsyncWebServer 经典做法（foxblock/esp-captive-portal）：
 *    用 DNSServer 把所有 DNS 答成 AP IP，触发各系统 CNA 弹窗；但对我们而言
 *    Core 3.x 的 DNSServer.stop() 停不干净，所以下面改用自己的 WiFiUDP DNS 服务。
 *  - 各系统连通性探测端点（generate_204 / hotspot-detect.html / ncsi.txt 等）：
 *    一律 302 到门户首页，让系统始终判定「有门户」→ CNA 弹窗保持打开、不自动关闭。
 *    （按用户要求：放行能上网，但门户弹窗不消失。代价：设备可能显示"无 Internet/需登录"。）
 *  - WiFiManager / ESPAsync_WiFiManager：设置页「扫描附近 WiFi → 选一个 → 输密码配网」
 *    的交互范式，本版用纯 HTML 表单（不依赖 JS）复刻。
 *
 * 【云控 DNS 白/黑名单】（v4，取代旧的三种本地模式）：
 *   放行规则【不再本地配置】，改由云端按「设备唯一 ID」下发：
 *     GET <云控地址>?dev=<DEVICE_ID>  →  {"allow":"a.com,b.com","block":"x.com","url":"https://..."}
 *   ■ 每 5 分钟自动同步一次（有上行时），串口 SYNC 可手动立即同步；拉取失败用 NVS 缓存的
 *     上次配置离线运行。云端示例见 cloudflare-worker.js（Cloudflare / EdgeOne 均可部署）。
 *   ■ 判定：未放行=全劫持；放行后「探测域名」=本地应答（保持 CNA 弹窗）；
 *     黑名单命中=NXDOMAIN；白名单非空且域名不在名单=NXDOMAIN；其余=真实转发。
 *     白名单留空=不限制（除黑名单外全放行）；黑名单始终优先。
 *   ■ 设备唯一 ID = 前缀 + efuse MAC（如 CP-A1B2C3D4E5F6），见「设置→关于本设备」。
 *
 * 【软限制，如实说明（不是 bug）】：L2 桥只按 MAC 转发，没有按域名的包过滤钩子。
 *   白/黑名单本质是「只给/不给这些域名做真实 DNS 解析」。能挡住浏览器输网址访问，但挡不住
 *   直连 IP、客户端自带 DoH、已缓存的解析结果、同 IP 上的其它服务。硬隔离请在上级网络做。
 *
 * 【Web 界面】（连上热点后浏览器打开 192.168.4.1）：
 *   首页 /        ：游戏启动器风格（问候语 / 通往外部世界按钮 / 右上齿轮）
 *   跳转网页 /go  ：解锁 + 302 跳到目标网址（这一步才真正开始放行）
 *   设置   /config：悬浮窗口（网络 / 关于本设备），首页右上齿轮直接打开；不在界面展示云控细节
 *   跳转网址由云端 url 字段下发，本地不配置（离线沿用上次缓存）
 *   日志   /logs  ：实时显示串口日志（meta refresh 自动刷新）
 *
 * 【稳定性已修复的历史坑（都保留）】：
 *   1) Core 3.x 的 DNSServer.stop() 停不掉 53 端口劫持 → 全程单 WiFiUDP，绝不 stop。
 *   2) 转发 socket 反复 stop/begin 重建 → lwIP pcb/堆耗尽，sendto 报 errno=12(ENOMEM)。
 *      修法：绑 ANY:49152，在 dnsTask(core0) 内只 begin 一次，永不重建。
 *   3) AP_STA 单射频下 STA 盲扫全信道关联常被 AP 占用射频而漏掉目标 → NO_AP_FOUND（即使
 *      扫描明明能看到它）。修法：connectUplink() 先定位上级信道、再 begin(ssid,pass,ch) 直连；
 *      softAP 也钉到同一信道，保证两边同频。
 *   4) STA 省电致连上后掉线 → setSleep(false)。
 *   5) 转发包漏 memcpy 致畸形查询 → buildFwdPacket 先整包复制再改事务号。
 *   6) 【热点消失根治】setAutoReconnect(true) 每次掉线都由驱动层全信道扫描重连，
 *      AP_STA 单射频下会把 AP 信标挤掉 → 运行一段时间后「热点彻底搜不到」。
 *      修法：全局 setAutoReconnect(false)，重连改由 uplinkTick 用 knownCh+BSSID 直连
 *      （不扫描）做退避；另加 AP_STOP 看门狗，AP 被停且未自恢复时重新 softAP 拉起。
 *      绝不整机重启。boot 也改为非阻塞，不 delay 卡 12s。
 */

#if !defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR < 3
#error "本程序需要 Arduino-ESP32 Core 3.x（IDF 5.5 的 L2 rxcb API）。请在开发板管理器里升级到 3.x。"
#endif

#include <WiFi.h>
#include <WebServer.h>        // ESP32 自带同步 WebServer，够用且简单
#include <WiFiUdp.h>          // 官方文件名 WiFiUdp.h；写 WiFiUDP.h 在 Linux/Mac 找不到
#include <Preferences.h>      // NVS：网页配置断电不丢
#include <Esp.h>              // ESP.restart / getEfuseMac / getChipModel 等硬件信息
#include <HTTPClient.h>       // 云控配置拉取 + OTA 固件下载
#include <WiFiClientSecure.h> // HTTPS 云控/固件（setInsecure 免证书，见 otaStart/cloudSyncNow）
#include <Update.h>           // OTA 固件写入（esp32 httpUpdate 的底层）
#include <esp_wifi.h>         // esp_wifi_set_ps / set_bandwidth：ESP32 中继旋钮
#include <esp_netif.h>        // esp_netif_receive / dhcps_stop / set_ip_info：L2 桥投递与配网态切换
// ★ L2 透明桥所用 IDF 内部 API（已核对本机 IDF 5.5 libnet80211.a 符号 + 反汇编确认签名）：
//   wifi_rxcb_t 为 3 参数 (void *buf, uint16_t len, void *eb)，收到的是 802.3 Ethernet 帧。
extern "C" {
  typedef esp_err_t (*wifi_rxcb_t)(void *buf, uint16_t len, void *eb);
  esp_err_t esp_wifi_internal_reg_rxcb(wifi_interface_t ifx, wifi_rxcb_t fn);
  int esp_wifi_internal_tx(wifi_interface_t wifi_if, void *buf, uint16_t len);
}
#include <stdarg.h>           // logf 用的 va_list
#include <string.h>
#include <errno.h>            // DNS 发送失败时打印 errno，便于区分「无路由」与「内存不足」

// ★★★ 出厂默认值：没有云控 / 没有网页配置时生效 ★★★
const char* TARGET_URL = "https://example.com/";
const char* AP_SSID  = "Free-WiFi";          // 热点名（开放无密码，弹窗兼容性最好）
const char* STA_SSID = "Your-SSID";          // 上级 2.4G WiFi 名（外网出口）
const char* STA_PASS = "password";          // 上级 WiFi 密码

// ---- 云控配置 ----
const char* CLOUD_URL_DEFAULT = "https://portal.yuelunovo.dpdns.org/config"; // 云控接口（CF 代理自定义域名，国内可直连）
#define FW_VERSION "4.0.0-cloud"             // 软件版本（关于本设备显示）
#define DEVICE_ID_PREFIX "CP-"               // 设备唯一 ID 前缀，后接 12 位 efuse MAC
#define CLOUD_SYNC_MS 300000UL               // 云控自动同步周期 5 分钟
#define CLOUD_LIST_MAX 256                   // 云控下发的 allow/block 名单长度上限（逗号分隔域名）
#define CLOUD_URL_MAX  192                   // 云控地址长度上限

// 设备唯一 ID（efuse MAC 恒定，出厂烧录，不受恢复出厂影响）
char deviceId[32] = "";
String cloudUrl = "";                        // 当前云控地址（本地持久化）
String cloudAllow = "", cloudBlock = "";     // 云控下发的名单（String 仅低频更新；热路径用固定 char 快照）
bool   cloudOnline = false;                  // 最近一次云控拉取是否成功
bool   cloudAuthorized = false;              // 云端是否授予本设备使用权（false=禁止放行/跳外网）
bool   cloudNeedSync = false;                // 拿到上行 IP 后置位，loop 里尽快拉一次（HTTP 阻塞不放事件回调）
uint32_t cloudLastSync = 0;                  // 最近一次成功同步的 millis()
String cloudLastError = "";                  // 最近一次同步失败原因（设置页显示）
String otaUrl = "";                          // 云端下发的最新固件地址（设置页/串口 OTA 用）
String otaVersion = "";                      // 云端下发的最新固件版本号（关于本设备显示对比）
String otaSkipVersion = "";                  // 用户取消过的版本（同一版本不再弹窗）
bool   otaPromptPending = false;             // 非强制升级：首页弹「确认 / 取消」
uint32_t otaAutoAt = 0;                      // 强制升级：到时在 loop 里直接升级并重启
// 热路径零分配快照：DNS 任务(core0)只读这里，云控更新(core1)时短暂持锁 memcpy。
// 避免 core0 在 seedMux 内读 String::c_str() 时与 core1 的 String 写入形成堆锁反转（历史卡死根因）。
portMUX_TYPE cloudMux = portMUX_INITIALIZER_UNLOCKED;
char allowSnap[CLOUD_LIST_MAX] = "", blockSnap[CLOUD_LIST_MAX] = "";

// 系统「联网检测」域名：只用于连通性探测，不是内容网站。三种模式都本地应答。
const char* PROBE_HOSTS[] = {
  "clients3.google.com", "clients4.google.com", "connectivitycheck.gstatic.com",
  "www.gstatic.com", "www.google.com", "play.googleapis.com",
  "captive.apple.com", "www.apple.com", "www.airport.us", "www.appleiphonecell.com",
  // 微软探测用【裸域】：isProbeHost 匹配「等于或子域」，裸域可同时覆盖 www.msftconnecttest.com
  // 和浏览器地址栏里的 msftconnecttest.com/redirect（不带 www）——后者曾漏劫持，解析到真实 IP
  // 2.17.106.142:443 导致证书错误、门户加载不出来。
  "msftconnecttest.com", "msftncsi.com", "ipv6.msftncsi.com", "dns.msftncsi.com",
  "detectportal.firefox.com", "success.t-mobile.com", "connectivity-check.ubuntu.com",
  "nmcheck.gnome.org"
};

const byte DNS_PORT = 53;
IPAddress apIP(192, 168, 4, 1), netMask(255, 255, 255, 0);
WebServer web(80);

// ★ AP 信道策略（根治"热点经常断"）：
//   auto(默认)=softAP channel 0，让 IDF 统一管理 AP/STA 同信道，STA 重连不再触发
//   "手动固定 vs 驱动自动跟随"打架 → 不再停 AP/踢客户端。翻车历史是国家码调用所致，
//   该调用已移除。若个别机型 auto 起不来，串口发 APCH=fixed 切回手动跟随（无需重烧）。
//   串口 APCH 查询当前策略。
bool apAutoChannel = true;

// 全生命周期唯一 DNS 服务：dnsIn 固定绑 192.168.4.1:53，绝不 stop/start。
WiFiUDP   dnsIn, dnsOut;
bool hasUplink = false, unlocked = false, proved = false;

// 上级 DNS 候选（按优先级自动轮换）：下发 DNS → 网关 → 国内公共 DNS → 8.8.8.8
#define DNS_UP_MAX 6
IPAddress dnsUp[DNS_UP_MAX];
int dnsUpCount = 0, dnsUpIdx = 0;
uint32_t lastSendErrLog = 0;
bool dnsUpBound = false;  // 转发 socket 是否已 begin 一次（绑 ANY:49152，成功后永不重建）

// 并发在途查询表：事务号高 4 位编码槽位（slot<<12），所以上限正好 16，用满无冲突。
// 后台服务洪水时 8 槽常被打满 → 覆盖最老查询 → 那台客户端干等 1.5s 超时重发，恶性循环。
// 提到 16 槽（仅多 ~1KB 静态内存，heap 170KB 空闲完全够），大幅减少覆盖。
#define DNS_HOST_MAX 128   // 域名缓冲上限；所有 DNS 热路径共用，零堆分配
#define DNS_PEND_MAX 16
struct DnsPend {
  bool active = false;
  IPAddress who;
  uint16_t port = 0, id = 0, proxy = 0;
  uint32_t sent = 0;
  char host[DNS_HOST_MAX];   // 固定缓冲：应答回填缓存用，零堆分配
};
DnsPend dnsPend[DNS_PEND_MAX];
uint16_t dnsTxSeq = 1;
// ★ 上级发包冷却：三路全失败连续 N 次说明 lwIP pbuf 池被打干，暂停转发一小段时间
//   让池子恢复，期间查询本地回 NXDOMAIN。避免「失败→客户端重发→更失败」的死亡螺旋。
uint32_t dnsSendCoolUntil = 0;
uint8_t  dnsSendFailStreak = 0;
// ★  fastest-upstream：竞速的 3 路里，记住真正先回包的那一个。后续查询优先单发这一路
//   （1 个包而非 3 个），大幅降低 lwIP pbuf 压力；只有它连续失败才退回三路重新探测。
//   只在 dnsTask(core0) 内读写，无需临界区。
IPAddress dnsFastUp(0, 0, 0, 0);
uint8_t  dnsFastMiss = 0;

// ---- DNS 应答缓存：后台服务（steam/epic/google 等）反复查同样域名，缓存命中本地秒回 ----
// 目的：大幅减少转发到上级的查询量，避免 8 槽被打满 → 新查询被丢 → 客户端干等超时 → 「非常卡」。
#define DNS_CACHE_MAX 96
#define DNS_CACHE_TTL 300000UL   // 缓存 5 分钟：后台服务反复查同样域名时本地秒回，转发量降一个数量级。
                                 // 5 分钟足够覆盖 DNS 洪水，又短于多数 CDN IP 变更周期。
                                 // 注意：本地劫持（未放行）那是另一条路径，TTL 仍 5s，不受此项影响。
struct DnsCacheEntry {
  char host[DNS_HOST_MAX];
  uint32_t ip = 0;        // a.b.c.d 顺序组合的 4 字节整数（0 = 空）
  uint32_t expire = 0;    // millis() 绝对时间
};
DnsCacheEntry dnsCache[DNS_CACHE_MAX];
int dnsCacheCursor = 0;   // 环形覆盖指针

// ---- 客户端播种（借鉴 XDFWeb）：新设备接入后先"全劫持"几秒，保证系统一定看到门户 ----
// 各厂商探针域名猜不全，靠白名单会漏。做法是：新客户端前 N 条查询（或 M 秒内）
// 一律答成门户 IP；等它第一次真的访问到网关，就结束播种、转入正常模式。
// 前置声明（本块在 logf / isProbeHost 定义之前用到它们）
void logf(const char* fmt, ...);
bool isProbeHost(const String& host);
// ★ 纯 C 版本：零堆分配。dnsTask 在 seedMux 自旋锁临界区内必须用它，
//   绝不能用 String 版（String(".")+p 会 malloc → 锁顺序反转 → 整板卡死）。
bool isProbeHostC(const char* host);
#define SEED_CLIENT_MAX 6
#define SEED_MAX_Q      8
#define SEED_MS         20000UL
struct SeedClient {
  uint32_t ip = 0;
  uint32_t firstMs = 0;
  uint8_t  qcount = 0;
  bool     used = false;
  bool     seeded = false;   // 已真正访问过门户 → 停止播种
};
SeedClient seedClients[SEED_CLIENT_MAX];
// 运行时学习到的额外探针域名（逗号分隔，如设备访问 /generate_204 时记下其 Host）
// ★ 固定缓冲 + 纯 C 字符串操作：seedMux 是自旋锁临界区，里面绝不能做 String 堆分配
//   （substring / += 都会 malloc）。core0 dnsTask 与 core1 WebServer 都会进这把锁，
//   临界区内 malloc 会与 lwIP/WebServer 的堆锁形成锁顺序反转 → 死锁 → 门户页加载不出来。
#define EXTRA_PROBE_CAP 256
char extraProbeHosts[EXTRA_PROBE_CAP] = "";
bool seedWild = false;    // 串口/调试：强制全劫持
// ★ 播种状态跨核共享：dnsTask(core0) 读写 seedClients/extraProbeHosts，Web 回调(core1) 也写。
//   不加保护会堆损坏（String 并发写）→ WebServer 返回 500 / 系统卡死。用独立临界区。
portMUX_TYPE seedMux = portMUX_INITIALIZER_UNLOCKED;

SeedClient* seedFind(uint32_t ip) {
  for (int i = 0; i < SEED_CLIENT_MAX; i++)
    if (seedClients[i].used && seedClients[i].ip == ip) return &seedClients[i];
  return nullptr;
}
SeedClient* seedEnsure(uint32_t ip) {
  SeedClient* c = seedFind(ip);
  if (c) return c;
  for (int i = 0; i < SEED_CLIENT_MAX; i++)
    if (!seedClients[i].used) {
      seedClients[i] = SeedClient{ip, millis(), 0, true, false};
      return &seedClients[i];
    }
  // 槽满：覆盖最早接入的
  int oldest = 0;
  for (int i = 1; i < SEED_CLIENT_MAX; i++)
    if ((int32_t)(seedClients[i].firstMs - seedClients[oldest].firstMs) < 0) oldest = i;
  seedClients[oldest] = SeedClient{ip, millis(), 0, true, false};
  return &seedClients[oldest];
}
void seedResetAll() {
  for (int i = 0; i < SEED_CLIENT_MAX; i++) seedClients[i].used = false;
}
// 客户端真的访问到网关（任意门户页）：结束播种（core1 Web 回调调用，加临界区）
void seedMarkVisited(const IPAddress& ip) {
  portENTER_CRITICAL(&seedMux);
  SeedClient* c = seedFind((uint32_t)ip);
  if (c) c->seeded = true;
  portEXIT_CRITICAL(&seedMux);
}
// 判断域名是否额外探针（学习到的），逗号分隔匹配基础域/子域。
// ★ 纯 C 实现，零堆分配：可能被在 seedMux 临界区内调用，绝不能 new/malloc。
bool isExtraProbe(const String& host) {
  const char* h = host.c_str();
  int hl = (int)strlen(h);
  const char* p = extraProbeHosts;
  while (*p) {
    const char* comma = strchr(p, ',');
    int len = comma ? (int)(comma - p) : (int)strlen(p);
    // 去首尾空格
    while (len > 0 && *p == ' ') { p++; len--; }
    while (len > 0 && p[len - 1] == ' ') len--;
    if (len > 0 && len <= hl) {
      // 精确匹配：host == one
      if (len == hl && strncmp(h, p, len) == 0) return true;
      // 子域匹配：host 以 "." + one 结尾（如 sub.connect.rom.miui.com 命中 connect.rom.miui.com）
      if (hl > len && h[hl - len - 1] == '.' && strncmp(h + (hl - len), p, len) == 0) return true;
    }
    if (!comma) break;
    p = comma + 1;
  }
  return false;
}
// 学习探针域名：设备访问 /generate_204 等路径时的 Host 记下来，下次开机前都算探针
// 播种判定（纯函数，可独立验证）：客户端是否处于「前 N 条查询强制劫持」窗口
bool seedShouldHijack(bool seeded, uint8_t qcount, uint32_t firstMs, uint32_t nowMs, bool wild) {
  if (wild) return true;                       // 调试：强制全劫持
  if (seeded) return false;                    // 已访问过门户：结束播种
  if (qcount >= SEED_MAX_Q) return false;      // 查询数超限
  return (int32_t)(nowMs - firstMs) < (int32_t)SEED_MS;   // 20 秒窗口（回绕安全）
}
void learnProbeHost(const String& hostIn, const String& uri) {
  if (uri.indexOf("generate_204") < 0 && uri.indexOf("gen_204") < 0 &&
      uri.indexOf("connecttest") < 0 && uri.indexOf("ncsi") < 0 &&
      uri.indexOf("success.txt") < 0 && uri.indexOf("hotspot-detect") < 0) return;
  String h = hostIn; h.trim();
  int colon = h.indexOf(':'); if (colon >= 0) h = h.substring(0, colon);
  if (!h.length() || h.length() > 96) return;
  bool learned = false;
  const char* add = h.c_str();
  int addLen = (int)strlen(add);
  portENTER_CRITICAL(&seedMux);
  if (!isExtraProbe(h) && !isProbeHost(h)) {
    size_t used = strlen(extraProbeHosts);
    size_t need = used + (used ? 1u : 0u) + (size_t)addLen;
    if (need < EXTRA_PROBE_CAP) {           // 留 1 字节给结尾 '\0'
      if (used) extraProbeHosts[used++] = ',';
      memcpy(extraProbeHosts + used, add, addLen);
      extraProbeHosts[used + addLen] = '\0';
      learned = true;
    }
  }
  portEXIT_CRITICAL(&seedMux);
  if (learned) logf("[CP] 学到探针域名：%s\n", add);
}

// 查缓存：命中且未过期返回 true，ip 为 a.b.c.d 顺序的整数（纯 C，零分配）
bool dnsCacheGet(const char* host, uint32_t* ip) {
  if (!host || !*host) return false;
  uint32_t now = millis();
  for (int i = 0; i < DNS_CACHE_MAX; i++) {
    if (dnsCache[i].ip && strcmp(dnsCache[i].host, host) == 0) {
      if ((int32_t)(dnsCache[i].expire - now) > 0) { *ip = dnsCache[i].ip; return true; }
      dnsCache[i].ip = 0;   // 过期，回收
      return false;
    }
  }
  return false;
}
// 写缓存：同名更新，否则环形覆盖最旧
void dnsCachePut(const char* host, uint32_t ip) {
  if (!host || !*host || !ip) return;
  for (int i = 0; i < DNS_CACHE_MAX; i++)
    if (dnsCache[i].ip && strcmp(dnsCache[i].host, host) == 0) {
      dnsCache[i].ip = ip; dnsCache[i].expire = millis() + DNS_CACHE_TTL; return;
    }
  strncpy(dnsCache[dnsCacheCursor].host, host, DNS_HOST_MAX - 1);
  dnsCache[dnsCacheCursor].host[DNS_HOST_MAX - 1] = 0;
  dnsCache[dnsCacheCursor].ip = ip;
  dnsCache[dnsCacheCursor].expire = millis() + DNS_CACHE_TTL;
  dnsCacheCursor = (dnsCacheCursor + 1) % DNS_CACHE_MAX;
}

// 运行时生效配置（网页/串口可改）与 NVS 存储
Preferences prefs;
String effUrl, effAp, effSta, effPass;
bool usingSaved = false;
String serialLine;

// 上级 WiFi 最近一次断连原因
uint8_t lastDisconnectReason = 0;
char    lastDisconnectName[40] = "无";
uint32_t lastDisconnectMs = 0;     // 最近一次断开的时间戳（配网时用于「确定失败」提前结束）
// 断连诊断计数：区分「认证失败(密码/路由器踢)」与「beacon timeout(射频被挤/信号弱)」
uint32_t totalDisconnectCount = 0;   // 累计 STA 断连次数（诊断"莫名断掉"）
uint32_t beaconTimeoutCount = 0;     // 其中 reason 200 (BEACON_TIMEOUT) 次数
uint32_t apStopCount = 0;            // AP 被驱动停止次数（诊断"热点消失"）

// 配网尝试状态：密码错 / 连不上都【不落盘】，只有真正连上才算配好
String  attemptSsid, attemptPass;
uint32_t attemptStart = 0;
bool    attemptActive = false;
int     attemptSeenCh = 0;    // 本次配网尝试定位到的上级信道（重试时直连，避免再全信道扫描）
uint8_t attemptRetries = 0;   // AUTH_EXPIRE 属瞬时失败，结果页自动重试次数
const uint8_t ATTEMPT_RETRY_MAX = 3;

// 连续认证失败计数：执意保存错误密码后，autoReconnect 会后台重试；
// 若连续 N 次都是确定的认证失败，则停掉自动重连以保住热点（AP 不被反复打断）。
uint8_t consecAuthFail = 0;   // 连续认证失败次数：仅用于退避递增，不再有"停止重连"上限

// 最近 WiFi 扫描结果（设置页配网用，纯 HTML 表单无需 JS）
struct ScannedAP { String ssid; int32_t rssi; uint8_t ch; uint8_t enc; uint8_t bssid[6]; };
#define SCAN_MAX 32
ScannedAP scanList[SCAN_MAX];
int scanCount = 0;
uint32_t lastScanMs = 0;

uint32_t lastWifiCheck = 0;
int clientCount = 0;   // AP 当前接入客户端数（事件驱动维护，首页展示）
int lastUpCh = 0;      // 最近一次 STA 成功连上的上级信道（重连时直连，避免再扫描打断射频）
// ---- AP 存活看门狗 ----
// AP_STA 单射频下，AP 可能因信道重协商/驱动异常被停掉，此后无人重新拉起 → 热点彻底消失。
// 收到 AP_STOP 记时；若超过 AP_RECOVER_MS 仍未自行 AP_START，则由心跳重新 softAP 拉起。
uint32_t apStopAt = 0;
bool apStopSeen = false;
const uint32_t AP_RECOVER_MS = 15000UL;
uint32_t uplinkRetryAt = 0;  // 连续认证失败保护期结束时间：到点自动恢复重试，绝不永久停连
uint8_t upBssid[6] = {0};    // 扫描到的目标 AP 的 MAC（同 SSID 多个 AP/中继时锁定最强的那个，防止连错弱 BSS）

// ---------- 日志环形缓冲（网页 /logs 实时显示）----------
// 所有 logf 同时打串口 + 追加到 logBuf；超过上限就丢弃最旧部分。
// ★ 固定 char 缓冲，零堆分配：logf 被 core0(DNS) 和 core1(Web/事件) 同时调用，
//   原来的 String logBuf += / substring 在 logMux 自旋锁内 malloc → 锁顺序反转会整板卡死。
#define LOG_CAP 4096
static char logBuf[LOG_CAP];
static unsigned logLen = 0;
bool verboseLog = false;   // DNS 逐条日志开关：默认关，避免后台服务 DNS 洪水刷屏拖慢 loop→网络栈；串口 LOG=1 打开
portMUX_TYPE logMux = portMUX_INITIALIZER_UNLOCKED;
void logf(const char* fmt, ...) {
  char tmp[300];
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);
  if (n <= 0) return;
  Serial.print(tmp);   // Serial 内部自有锁，放临界区外，避免关中断时做慢 IO
  size_t add = strlen(tmp);
  portENTER_CRITICAL(&logMux);
  if (add >= LOG_CAP) {                       // 极长单行：只留尾部
    memcpy(logBuf, tmp + add - (LOG_CAP - 1), LOG_CAP - 1);
    logLen = LOG_CAP - 1;
  } else {
    if (logLen + add > LOG_CAP) {             // 丢弃最旧部分，腾出空间
      size_t drop = logLen + add - LOG_CAP;
      memmove(logBuf, logBuf + drop, logLen - drop);
      logLen -= drop;
    }
    memcpy(logBuf + logLen, tmp, add);
    logLen += add;
  }
  logBuf[logLen] = 0;
  portEXIT_CRITICAL(&logMux);
}
// 网页日志页读取：临界区内只做 memcpy，String 构造放到锁外
String logBufSnapshot() {
  char tmp[LOG_CAP];
  portENTER_CRITICAL(&logMux);
  memcpy(tmp, logBuf, logLen);
  tmp[logLen] = 0;
  portEXIT_CRITICAL(&logMux);
  return String(tmp);
}

// ---------- 配置校验：防 CRLF 注入 Location 头、防写坏字符串 ----------
bool safeField(const String& s, int maxLen) {
  if ((int)s.length() > maxLen) return false;
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s.charAt(i);
    unsigned char uc = (unsigned char)c;
    if (c == '"' || c == '\\' || uc < 32) return false;
  }
  return true;
}
bool validUrl(const String& u) {
  if (!(u.startsWith("http://") || u.startsWith("https://"))) return false;
  return safeField(u, 200) && u.length() >= 10;
}

const char* wifiStatusText(int s) {
  switch (s) {
    case 0: return "空闲";
    case 1: return "找不到该 SSID（5G/名称错/太远）";
    case 2: return "扫描完成";
    case 3: return "已连接";
    case 4: return "认证失败（密码错/加密方式不支持）";
    case 5: return "连接丢失";
    case 6: return "已断开";
    default: return "未知";
  }
}
const char* wifiReasonHint(const char* name) {
  if (!name || !*name) return "无明确原因，优先怀疑信号太弱或供电不足";
  if (strstr(name, "NO_AP_FOUND"))
    return "找不到该 AP：多半是 5G/双频合一、SSID 写错、路由器没开或离太远（ESP32 只支持 2.4G）";
  if (strstr(name, "AUTH_FAIL") || strstr(name, "4WAY_HANDSHAKE") ||
      strstr(name, "HANDSHAKE_TIMEOUT") || strstr(name, "MIC_FAILURE"))
    return "密码错；或上级是 WPA3-only / 双频合一( band steering ) / MAC 过滤 / 信号太弱。"
           "请试：改路由器为 WPA2-PSK(AES)、关双频合一、把 2.4G 单独起个名字";
  if (strstr(name, "AUTH_EXPIRE") || strstr(name, "ASSOC_EXPIRE"))
    return "认证超时：信号太弱、密码错，或路由器主动踢设备";
  if (strstr(name, "BEACON_TIMEOUT"))
    return "信标丢失：信号太弱、上级路由器重启，或 AP/STA 信道冲突";
  if (strstr(name, "ASSOC_FAIL") || strstr(name, "NOT_ASSOCED"))
    return "关联失败：路由器接入数满、开了 MAC 过滤，或信号太弱";
  if (strstr(name, "AP_INITIATED") || strstr(name, "ASSOC_LEAVE"))
    return "路由器主动断开：检查黑名单 / 接入数上限 / 弱信号踢除";
  if (strstr(name, "CONNECTION_FAIL"))
    return "连接失败：信号弱或上级路由器拒绝";
  return "少见原因，先看信号强度与供电";
}

// 前向声明：事件回调里会用到，定义在后文（Arduino 自动原型可省，显式声明便于阅读与桩检查）
void initUpstreamDns();
void bindUpstream();
void connectUplink(const String& ssid, const String& pass, int knownCh, const uint8_t* bssid = nullptr); // 前向声明（默认参数只写这里）
extern volatile bool bridgeActive;
void bridgeEnter();          // STA 拿到 IP → 切入 L2 透明桥（关闭 AP DHCP / NAPT，注册 rxcb）
void bridgeLeave();          // STA 断开 → 退回配网态（192.168.4.1 + AP DHCP + socket DNS）
void uplinkLog(const char* tag);
void handleWifiResult();                 // 配网结果页：连上才算配好，密码错直接报错不落盘
void handleWifiForce();                  // 配网失败仍要保存此配置（后台持续重试）
const char* provFailHint(uint8_t r);     // 配网失败原因中文提示
void cloudSyncNow(bool manual);          // 立即从云端拉取白/黑名单（manual=true 时写串口日志）
bool otaStart(const String& url);         // 从 URL 拉取固件并 OTA（同步返回是否成功启动升级）
String urlEncode(const String& s);       // 拼 href 查询参数用

// WiFi 事件回调：诊断 + 状态同步（事件驱动，参考 MycilaESPConnect 的状态机思路，比轮询更稳）
void onStaDisconnected(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev != ARDUINO_EVENT_WIFI_STA_DISCONNECTED) return;
  uint8_t r = info.wifi_sta_disconnected.reason;
  lastDisconnectReason = r;
  lastDisconnectMs = millis();
  totalDisconnectCount++;
  if (r == 200) beaconTimeoutCount++;   // 上级 beacon 超时：射频被 AP 挤占或信号太弱，非密码问题
  const char* nm = WiFi.disconnectReasonName((wifi_err_reason_t)r);
  strncpy(lastDisconnectName, (nm && *nm) ? nm : "UNKNOWN", sizeof(lastDisconnectName) - 1);
  lastDisconnectName[sizeof(lastDisconnectName) - 1] = 0;
  hasUplink = false;   // 同步门户首页「上行」状态
  bridgeLeave();       // 退回配网态（注销 rxcb、恢复 192.168.4.1 + AP DHCP）
  logf("[CP] STA 断开原因：%u - %s | %s\n", r, lastDisconnectName, wifiReasonHint(lastDisconnectName));
  // 连续认证失败保护：出现确定的认证/连接失败，累计计数；达到上限就停掉自动重连，
  // 避免「执意保存错误密码」后驱动层每轮重连反复打断 AP 信标（否则又变「热点又没了」）。
  // 用户可到设置页点「重新连接」手动再试；配置本身已落盘、不会丢。
  // ★ 驱动层自动重连已全局关闭：WiFi.begin() 失败后不会自己再试。
  //   所以「每一次」掉线都必须在这里安排一次受控退避重试，否则上级永久离线。
  //   认证类失败退避递增（连续失败越多间隔越长，最少打扰 AP），非认证类固定 30s。
  bool authFail = (r==202 || r==15 || r==204 || r==2 || r==23 || r==201);
  if (authFail) {
    consecAuthFail++;
    uint32_t backoff = 30000UL * consecAuthFail;              // 30s, 60s, 90s...
    if (backoff > 180000UL) backoff = 180000UL;               // 封顶 3 分钟
    if (!uplinkRetryAt) uplinkRetryAt = millis() + backoff;   // 已有待重试就不覆盖，避免刷屏
    logf("[CP] 连接失败（连续 %u 次），%u 秒后受控直连重试（不扫描、保护热点）；"
         "也可到设置页点「重新连接」立即重试\n", (unsigned)consecAuthFail, (unsigned)(backoff/1000));
  } else {
    // 非认证类掉线（beacon timeout / reason 200 等）：固定 30s 退避直连
    consecAuthFail = 0;
    if (!uplinkRetryAt) {
      uplinkRetryAt = millis() + 30000UL;
      logf("[CP] 上级 WiFi 掉线（非认证类），30s 后受控直连重试（不扫描、保护热点）\n");
    }
  }
}

// STA 拿到 IP：事件驱动切入 L2 透明桥（不再开软件 NAPT）
void onStaGotIp(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev != ARDUINO_EVENT_WIFI_STA_GOT_IP) return;
  hasUplink = true;
  if (cloudUrl.length()) cloudNeedSync = true;   // 配网/重连成功 → 立即拉取云端配置（含使用权）
  initUpstreamDns();
  lastUpCh = WiFi.channel();   // 记下成功信道，重连时直连、不再全信道扫描打断射频
  consecAuthFail = 0;   // 连上了，清零「连续认证失败」计数
  uplinkRetryAt = 0;    // 连上了，取消退避重试
  bridgeEnter();        // 停 AP DHCP、设同网段门户 IP、挂 rxcb，数据面不再过 IP/NAPT
  logf("[CP] STA 已获 IP %s | 上级 DNS 候选 %d 个\n",
       WiFi.localIP().toString().c_str(), dnsUpCount);
  uplinkLog("上级 WiFi 恢复连接");
}

// AP 重启（信道自动跟随 STA 变化时驱动会重启 AP）：桥接态需重新确认管理 IP 与 DHCP 关闭
void onApStart(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev != ARDUINO_EVENT_WIFI_AP_START) return;
  apStopSeen = false; apStopAt = 0;   // AP 已恢复，撤销看门狗
  logf("[CP] 热点已(重新)启动\n");
  if (hasUplink && !bridgeActive) bridgeEnter();
}
// AP 被停（信道切换/驱动异常）：记时，交给 apWatchdog() 判断是否需要重新拉起。
void onApStop(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev != ARDUINO_EVENT_WIFI_AP_STOP) return;
  if (!apStopSeen) { apStopSeen = true; apStopAt = millis(); }
  apStopCount++;
  logf("[CP] !! 收到 AP_STOP（热点被停，累计 %u 次），启动 %u 秒恢复看门狗\n",
       (unsigned)apStopCount, (unsigned)(AP_RECOVER_MS/1000));
}

// AP 客户端上下线：首页显示「已连接 N 台设备」，也证明 AP 还活着（没掉）
void onApStaConnected(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev != ARDUINO_EVENT_WIFI_AP_STACONNECTED) return;
  clientCount++;
  logf("[CP] 客户端接入热点（当前 %d 台）\n", clientCount);
  // ★ 二次连接不弹登录提示的根因修复：
  //   播种槽按客户端 IP 复用，seeded=true 一旦置位就"永久"不再劫持；而旧逻辑只在
  //   onApStaDisconnected 里 clientCount<=0 时才 seedResetAll()。clientCount 是事件驱动计数，
  //   漏事件/多客户端/DHCP 粘滞同一 IP 都会让它归不了零 —— 于是重连时旧槽 seeded=true 仍在，
  //   seedShouldHijack 直接返回 false，只有列表内的探针域名被劫持，系统探测不到门户 → 不弹窗。
  //   修复：任何客户端（重新）接入都清空播种槽，让它下一次 DNS 查询重新进入劫持窗口。
  //   extraProbeHosts（学到的探针域名）不清空，保留跨连接的学习成果。
  portENTER_CRITICAL(&seedMux);
  seedResetAll();
  portEXIT_CRITICAL(&seedMux);
}
void onApStaDisconnected(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev != ARDUINO_EVENT_WIFI_AP_STADISCONNECTED) return;
  if (clientCount > 0) clientCount--;
  logf("[CP] 客户端离开热点（当前 %d 台）\n", clientCount);
  // 全部客户端离线：清空播种状态，下次连入（含系统重新探测）会重新弹门户口
  // 注意：seedClients 由 dnsTask(core0) 读写，事件回调在 core1，必须加同样的临界区，
  // 否则与 dnsTask 的 seedFind/seedEnsure 并发改写会损坏数组（之前串口 SEED 命令已加，这里漏了）。
  if (clientCount <= 0) {
    portENTER_CRITICAL(&seedMux);
    seedResetAll();
    portEXIT_CRITICAL(&seedMux);
  }
}

String htmlEscape(const String& s) {
  String o;
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s.charAt(i);
    if (c == '&') o += F("&amp;");
    else if (c == '<') o += F("&lt;");
    else if (c == '>') o += F("&gt;");
    else if (c == '"') o += F("&quot;");
    else o += c;
  }
  return o;
}

// ---------- 域名工具（纯函数，可脱离 Arduino 单独验证）----------
String lowerAscii(String s) {
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s.charAt(i);
    if (c >= 'A' && c <= 'Z') s.setCharAt(i, c + 32);
  }
  return s;
}
String toHost(const String& in) {
  String s = in; s.trim();
  int p = s.indexOf("://");
  int a = (p >= 0) ? p + 3 : 0;
  int e = s.indexOf('/', a);
  if (e < 0) e = s.length();
  int q = s.indexOf('?', a); if (q >= 0 && q < e) e = q;
  int h = s.indexOf('#', a); if (h >= 0 && h < e) e = h;
  String host = s.substring(a, e);
  int colon = host.indexOf(':');
  if (colon >= 0) host = host.substring(0, colon);
  while (host.endsWith(".")) host = host.substring(0, host.length() - 1);
  return lowerAscii(host);
}
// ★★★ 以下 C 版本是 dnsTask(core0) 热路径专用：固定缓冲 + 纯 C，零堆分配 ★★★
// 2026-12-05 卡顿根因：旧版 isProbeHost / hostInList / dnsQuestion 全用 String，
// 每个 DNS 包 malloc 十几次；尤其 isProbeHost 在 seedMux 自旋锁内做 String(".")+p，
// 与 core1 的 WebServer 形成锁顺序反转 → 整板卡死。官方固件全程 char[] 所以不卡。

// 基础域/子域匹配（host、base 均已小写）
bool hostMatchC(const char* h, const char* b) {
  if (!h || !b || !*b) return false;
  size_t hl = strlen(h), bl = strlen(b);
  if (bl == hl) return strcmp(h, b) == 0;
  return hl > bl && h[hl - bl - 1] == '.' && strcmp(h + (hl - bl), b) == 0;
}
// URL / "host:port" → 纯 host（小写），写进调用方缓冲
void toHostC(const char* in, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!in) return;
  const char* s = in;
  while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
  const char* a = s;
  const char* sch = strstr(s, "://");
  if (sch) a = sch + 3;
  const char* e = strchr(a, '/');
  const char* q = strchr(a, '?');
  const char* hh = strchr(a, '#');
  if (q && (!e || q < e)) e = q;
  if (hh && (!e || hh < e)) e = hh;
  if (!e) e = a + strlen(a);
  size_t n = (size_t)(e - a);
  while (n && (a[n-1]==' '||a[n-1]=='\t'||a[n-1]=='\r'||a[n-1]=='\n')) n--;
  for (size_t i = 0; i < n; i++) if (a[i] == ':') { n = i; break; }
  while (n && a[n-1] == '.') n--;
  if (n >= cap) n = cap - 1;
  for (size_t i = 0; i < n; i++) { char c = a[i]; out[i] = (c>='A'&&c<='Z') ? (char)(c+32) : c; }
  out[n] = 0;
}
// ---------- DNS 处置判定枚举（C/String 两版共用）----------
enum { DNS_FORWARD = 0, DNS_LOCAL = 1, DNS_DENY = 2 };
// DNS_LOCAL=本地应答(A=192.168.4.1)  DNS_DENY=NXDOMAIN  DNS_FORWARD=真实转发上级
bool isProbeHostC(const char* h) {
  if (!h || !*h) return false;
  for (const char* p : PROBE_HOSTS) if (hostMatchC(h, p)) return true;
  return false;
}
bool isExtraProbeC(const char* h) {
  const char* p = extraProbeHosts;
  while (*p) {
    const char* comma = strchr(p, ',');
    size_t len = comma ? (size_t)(comma - p) : strlen(p);
    while (len && *p == ' ') { p++; len--; }
    while (len && p[len-1] == ' ') len--;
    if (len) {                                   // 先拷出来加 '\0'，不能直接把逗号段喂给 strcmp
      char one[DNS_HOST_MAX];
      if (len >= sizeof(one)) len = sizeof(one) - 1;
      memcpy(one, p, len); one[len] = 0;
      if (hostMatchC(h, one)) return true;
    }
    if (!comma) break;
    p = comma + 1;
  }
  return false;
}
// host 是否命中逗号列表；base 为空则用 fallback。全程栈上固定缓冲。
bool hostInListC(const char* hostIn, const char* bases, const char* fallback) {
  char host[DNS_HOST_MAX]; toHostC(hostIn, host, sizeof(host));
  const char* list = (bases && *bases) ? bases : fallback;
  if (!list || !*list) return false;
  const char* p = list;
  while (*p) {
    const char* comma = strchr(p, ',');
    size_t len = comma ? (size_t)(comma - p) : strlen(p);
    char one[DNS_HOST_MAX];
    if (len >= sizeof(one)) len = sizeof(one) - 1;
    memcpy(one, p, len); one[len] = 0;
    char b[DNS_HOST_MAX]; toHostC(one, b, sizeof(b));
    if (*b && hostMatchC(host, b)) return true;
    if (!comma) break;
    p = comma + 1;
  }
  return false;
}
// 云控判定（纯函数，零全局依赖，热路径直接传固定 char 名单快照）：
//   未放行          → DNS_LOCAL（全量劫持，保证弹窗）
//   放行+探测域名   → DNS_LOCAL（保持 CNA 弹窗不自动关）
//   命中黑名单      → DNS_DENY（黑名单始终优先）
//   白名单非空且不在名单 → DNS_DENY（白名单放行制）
//   其余            → DNS_FORWARD（真实转发）
uint8_t dnsActionC(const char* host, bool isUnlocked, const char* allow, const char* block) {
  if (!isUnlocked) return DNS_LOCAL;
  if (isProbeHostC(host)) return DNS_LOCAL;
  if (hostInListC(host, block, "")) return DNS_DENY;
  if (allow && allow[0] && !hostInListC(host, allow, "")) return DNS_DENY;
  return DNS_FORWARD;
}
// 把云控名单（String）安全发布到热路径快照：先在锁外生成固定 char，再短暂持锁 memcpy。
// core0 DNS 只读快照、绝不在这里读 String，避免锁内堆分配导致锁顺序反转卡死。
void publishCloudLists() {
  char a[CLOUD_LIST_MAX], b[CLOUD_LIST_MAX];
  strncpy(a, cloudAllow.c_str(), CLOUD_LIST_MAX - 1); a[CLOUD_LIST_MAX - 1] = 0;
  strncpy(b, cloudBlock.c_str(), CLOUD_LIST_MAX - 1); b[CLOUD_LIST_MAX - 1] = 0;
  portENTER_CRITICAL(&cloudMux);
  memcpy(allowSnap, a, sizeof(allowSnap));
  memcpy(blockSnap, b, sizeof(blockSnap));
  portEXIT_CRITICAL(&cloudMux);
}
// 解析查询第一个 question 的域名到 char 缓冲（已小写），返回 question 段结束偏移
int dnsQuestionC(const uint8_t* p, int n, char* out, size_t cap) {
  if (n < 17 || cap < 2) return -1;
  int i = 12; size_t o = 0; out[0] = 0;
  while (i < n) {
    int l = p[i];
    if ((l & 0xC0) || l > 63) return -1;
    if (l == 0) break;
    if (i + 1 + l > n) return -1;
    if (o + (size_t)l + (o ? 1u : 0u) >= cap) return -1;
    if (o) out[o++] = '.';
    for (int k = 0; k < l; k++) { char c = (char)p[i+1+k]; if (c>='A'&&c<='Z') c += 32; out[o++] = (char)c; }
    out[o] = 0;
    i += 1 + l;
  }
  if (i + 4 >= n || o == 0) return -1;
  return i + 5;
}

// ---- 以下 String 版本供网页/串口/测试使用（低频，不在 DNS 热路径）----
bool isProbeHost(const String& host) { return isProbeHostC(host.c_str()); }
bool hostInList(const String& hostIn, const String& baseList, const String& fallback) {
  return hostInListC(hostIn.c_str(), baseList.c_str(), fallback.c_str());
}
bool hostBlocked(const String& host) { return hostInListC(host.c_str(), blockSnap, ""); }

// ---------- DNS 处置判定（String 包装，供网页/测试使用；读当前名单快照）----------
uint8_t dnsAction(const String& hostIn, bool isUnlocked) {
  return dnsActionC(hostIn.c_str(), isUnlocked, allowSnap, blockSnap);
}
int dnsQuestion(const uint8_t* p, int n, String& out) {
  char b[DNS_HOST_MAX];
  int r = dnsQuestionC(p, n, b, sizeof(b));
  out = b;
  return r;
}
int buildNxDomain(const uint8_t* q, int qend, uint8_t* out, int outCap) {
  if (qend < 12 || qend > outCap) return 0;
  memcpy(out, q, qend);
  out[2] |= 0x80; out[3] = (out[3] & 0xF0) | 0x03;
  out[6] = out[7] = out[8] = out[9] = out[10] = out[11] = 0;
  return qend;
}
uint16_t dnsQType(const uint8_t* q, int qend) {
  return qend >= 16 ? (uint16_t)((q[qend - 4] << 8) | q[qend - 3]) : 0;
}
// 本地应答：A/ANY -> 一条 A 指向 192.168.4.1；其它（尤其 AAAA）-> 空 NOERROR
int buildLocalReply(const uint8_t* q, int qend, uint16_t qtype,
                    const IPAddress& localIP, uint8_t* out, int outCap) {
  bool withA = (qtype == 1 || qtype == 255);
  if (qend < 12 || qend + (withA ? 16 : 0) > outCap) return 0;
  memcpy(out, q, qend);
  out[2] |= 0x80; out[3] = 0x80;
  out[6] = out[7] = out[8] = out[9] = out[10] = out[11] = 0;
  if (!withA) return qend;
  int k = qend;
  out[k++] = 0xC0; out[k++] = 0x0C;
  out[k++] = 0x00; out[k++] = 0x01;
  out[k++] = 0x00; out[k++] = 0x01;
  // TTL 5s（不是 30s）：放行后客户端系统缓存的 192.168.4.1 尽快过期，
  // 否则放行后 30s 内访问外网域名仍命中旧缓存 → 打不开。探测域名短 TTL 也让弹窗更稳。
  out[k++] = 0x00; out[k++] = 0x00; out[k++] = 0x00; out[k++] = 0x05;
  out[k++] = 0x00; out[k++] = 0x04;
  out[k++] = localIP[0]; out[k++] = localIP[1]; out[k++] = localIP[2]; out[k++] = localIP[3];
  out[7] = 1;
  return k;
}

// ============================================================
// L2 透明桥 + MAC-NAT（架构重写：彻底绕开软件 NAPT）
// ============================================================
// 客户端连 ESP32 热点，但 IP/网关/公网出口全部来自上级路由器 DHCP；放行后的包
// 只在 L2 层改写 MAC 从 STA 发出、从 AP 送回，不进 IP 层、不做 NAPT/conntrack。
// ESP32 在上级同网段占一个管理 IP（网关段 .254）跑门户 + DNS 拦截，
// 所以「名义上从 ESP32 过，实际流量直奔上级」。
// 双态：
//   STA 未连 = 配网态：AP DHCP 192.168.4.1 + socket DNS（沿用原逻辑，保证能配网）
//   STA 已连 = 桥接态：停 AP DHCP、AP IP 设为同网段 .254、注册 rxcb、DNS 下沉到 L2
// ============================================================
volatile bool bridgeActive = false;
static uint8_t staMac[6] = {0};
static esp_netif_t* l2StaNetif = nullptr;
static esp_netif_t* l2ApNetif  = nullptr;
static uint32_t l2PktAp = 0, l2PktSta = 0, l2PktLocal = 0, l2PktDrop = 0;

#define L2_NAT_MAX 8
struct L2NatEntry { uint32_t ip; uint8_t mac[6]; uint32_t seq; bool used; };
static L2NatEntry l2Nat[L2_NAT_MAX];
static uint32_t l2NatSeq = 0;
static portMUX_TYPE l2NatMux = portMUX_INITIALIZER_UNLOCKED;

static inline uint16_t l2Rd16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t l2Rd32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static inline uint32_t l2Ip4(const uint8_t a, const uint8_t b, const uint8_t c, const uint8_t d) {
  return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)c << 8) | d;
}
uint16_t l2Csum16(const uint8_t* p, int n) {
  uint32_t s = 0;
  for (int i = 0; i < n; i += 2) s += ((uint32_t)p[i] << 8) | (i + 1 < n ? p[i + 1] : 0);
  while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
  return (uint16_t)~s;
}
void l2NatReset() {
  portENTER_CRITICAL(&l2NatMux);
  memset(l2Nat, 0, sizeof(l2Nat));
  l2NatSeq = 0;
  portEXIT_CRITICAL(&l2NatMux);
}
void l2NatLearn(uint32_t ip, const uint8_t* mac) {
  if (!ip || ip == 0xFFFFFFFFUL) return;
  portENTER_CRITICAL(&l2NatMux);
  int slot = -1, oldest = 0;
  for (int i = 0; i < L2_NAT_MAX; i++) {
    if (l2Nat[i].used && l2Nat[i].ip == ip) { slot = i; break; }
    if (!l2Nat[i].used && slot < 0) slot = i;
    if (l2Nat[i].used && l2Nat[i].seq < l2Nat[oldest].seq) oldest = i;
  }
  if (slot < 0) slot = oldest;
  l2Nat[slot].ip = ip;
  memcpy(l2Nat[slot].mac, mac, 6);
  l2Nat[slot].seq = ++l2NatSeq;
  l2Nat[slot].used = true;
  portEXIT_CRITICAL(&l2NatMux);
}
bool l2NatFind(uint32_t ip, uint8_t* mac) {
  if (!ip) return false;
  bool hit = false;
  portENTER_CRITICAL(&l2NatMux);
  for (int i = 0; i < L2_NAT_MAX; i++)
    if (l2Nat[i].used && l2Nat[i].ip == ip) { memcpy(mac, l2Nat[i].mac, 6); hit = true; break; }
  portEXIT_CRITICAL(&l2NatMux);
  return hit;
}
// DHCP Discover/Request 置广播标志：STA MAC 已被统一改写，上级 DHCP 若按 chaddr
// 单播回复会被 WiFi 硬件过滤；置位后上级广播回复可穿过桥到达正确客户端。
bool l2DhcpSetBroadcast(uint8_t* f, int len) {
  const int eh = 14;
  if (len < eh + 20 + 8 + 240 || f[eh + 9] != 17) return false;
  if (l2Rd16(f + eh + 20) != 68 || l2Rd16(f + eh + 22) != 67) return false;
  uint8_t* dhcp = f + eh + 28;
  if (dhcp[0] != 1 || dhcp[1] != 1) return false;                 // BOOTREQUEST
  if (dhcp[236] != 0x63 || dhcp[237] != 0x82 || dhcp[238] != 0x53 || dhcp[239] != 0x35) return false;
  uint8_t type = dhcp[242];
  if (type != 1 && type != 3) return false;                       // Discover / Request
  dhcp[10] |= 0x80;                                               // flags broadcast bit
  f[eh + 26] = 0; f[eh + 27] = 0;                                 // UDP checksum = 0
  return true;
}
// 从客户端 DNS query 的 802.3 帧直接构造完整应答帧，从 AP 侧发回；
// ansIp4 != nullptr → A 记录指向门户，nx=true → NXDOMAIN
int l2BuildDnsReply(const uint8_t* qf, int qlen, uint8_t* out, int outCap,
                    const uint8_t* ansIp4, bool nx) {
  const int eh = 14;
  if (qlen < eh + 20 + 8 + 12 || outCap < 600) return 0;
  int ihl = (qf[eh] & 0x0F) * 4;
  if (ihl < 20 || qlen < eh + ihl + 8 + 12) return 0;
  const uint8_t* qip  = qf + eh;
  const uint8_t* qudp = qf + eh + ihl;
  const uint8_t* qdns = qudp + 8;
  int qdnsLen = qlen - (int)(qdns - qf);
  char host[DNS_HOST_MAX];
  int qend = dnsQuestionC(qdns, qdnsLen, host, sizeof(host));
  if (qend <= 0) return 0;
  uint8_t dnsResp[560];
  int rn = nx ? buildNxDomain(qdns, qend, dnsResp, (int)sizeof(dnsResp))
              : buildLocalReply(qdns, qend, dnsQType(qdns, qend),
                  IPAddress(ansIp4[0], ansIp4[1], ansIp4[2], ansIp4[3]),
                  dnsResp, (int)sizeof(dnsResp));
  if (rn <= 0) return 0;
  int ipLen = 20 + 8 + rn;
  int total = eh + ipLen;
  if (total > outCap) return 0;
  memcpy(out, qf + 6, 6);        // dst = 客户端 MAC
  memcpy(out + 6, qf, 6);        // src = 上级网关 MAC
  out[12] = 0x08; out[13] = 0x00;
  memcpy(out + eh, qip, 20);
  out[eh] = 0x45; out[eh + 1] = 0;
  out[eh + 2] = (uint8_t)(ipLen >> 8); out[eh + 3] = (uint8_t)ipLen;
  out[eh + 4] = 0; out[eh + 5] = 0;
  out[eh + 6] = 0; out[eh + 7] = 0;
  out[eh + 8] = 64;              // TTL
  out[eh + 9] = 17;              // UDP
  out[eh + 10] = 0; out[eh + 11] = 0;
  memcpy(out + eh + 12, qip + 16, 4);   // src = 原 dst（客户端以为的 DNS）
  memcpy(out + eh + 16, qip + 12, 4);   // dst = 客户端 IP
  uint16_t ipcs = l2Csum16(out + eh, 20);
  out[eh + 10] = (uint8_t)(ipcs >> 8); out[eh + 11] = (uint8_t)ipcs;
  uint8_t* udp = out + eh + 20;
  udp[0] = qudp[2]; udp[1] = qudp[3];   // src port = 53
  udp[2] = qudp[0]; udp[3] = qudp[1];   // dst port = 客户端端口
  int ulen = 8 + rn;
  udp[4] = (uint8_t)(ulen >> 8); udp[5] = (uint8_t)ulen;
  udp[6] = 0; udp[7] = 0;               // IPv4 UDP checksum 允许为 0
  memcpy(udp + 8, dnsResp, rn);
  return total;
}

// AP 侧收包（客户端 → 上级 / 门户）
esp_err_t onApRx(void *buf, uint16_t len, void *eb) {
  if (!bridgeActive || len < 14) return ESP_OK;
  uint8_t* f = (uint8_t*)buf;
  uint16_t et = l2Rd16(f + 12);
  l2PktAp++;
  if (et == 0x0806 && len >= 14 + 28) {                     // ARP
    if (l2Rd16(f + 20) == 1) l2NatLearn(l2Rd32(f + 28), f + 22);
    memcpy(f, staMac, 6);
    esp_wifi_internal_tx(WIFI_IF_STA, f, len); l2PktSta++;
    return ESP_OK;
  }
  if (et != 0x0800 || len < 14 + 20) { l2PktDrop++; return ESP_OK; }
  int ihl = (f[14] & 0x0F) * 4;
  if (ihl < 20 || len < 14 + ihl) { l2PktDrop++; return ESP_OK; }
  uint8_t* ip = f + 14;
  uint32_t srcIp = l2Rd32(ip + 12);
  uint8_t myIp[4] = { apIP[0], apIP[1], apIP[2], apIP[3] };
  if (memcmp(ip + 16, myIp, 4) == 0) {
    // 目的就是本板门户（HTTP 80 / 探测端点）→ 直接投给 lwIP，由 WebServer 从 AP 回复
    if (l2ApNetif) { esp_netif_receive(l2ApNetif, buf, len, eb); l2PktLocal++; }
    return ESP_OK;
  }
  int uoff = 14 + ihl;
  if (ip[9] == 17 && len >= uoff + 8 + 12) {
    uint16_t sp = l2Rd16(f + uoff), dp = l2Rd16(f + uoff + 2);
    if (sp == 68 && dp == 67) l2DhcpSetBroadcast(f, len);
    if (dp == 53 && (f[uoff + 8 + 2] & 0x80) == 0) {         // 标准 DNS query
      const uint8_t* qdns = f + uoff + 8;
      char host[DNS_HOST_MAX];
      int qend = dnsQuestionC(qdns, len - (int)(qdns - f), host, sizeof(host));
      if (qend > 0) {
        uint8_t act = dnsActionC(host, unlocked && cloudAuthorized, allowSnap, blockSnap);
        if (act == DNS_FORWARD && !isProbeHostC(host)) {
          bool hijack = false;
          portENTER_CRITICAL(&seedMux);
          SeedClient* sc = seedEnsure((uint32_t)srcIp);
          if (sc) hijack = seedShouldHijack(sc->seeded, sc->qcount, sc->firstMs, millis(), seedWild);
          portEXIT_CRITICAL(&seedMux);
          if (hijack) act = DNS_LOCAL;
        }
        if (act != DNS_FORWARD) {
          static uint8_t rep[600];
          int rn = l2BuildDnsReply(f, len, rep, (int)sizeof(rep),
                                   act == DNS_LOCAL ? myIp : nullptr, act == DNS_DENY);
          if (rn > 0) { esp_wifi_internal_tx(WIFI_IF_AP, rep, rn); l2PktLocal++; }
          return ESP_OK;   // 本地处置，不往上级泄查询
        }
      }
    }
  }
  l2NatLearn(srcIp, f + 6);
  memcpy(f, staMac, 6);                // 所有客户端在上级只表现为一个 MAC
  esp_wifi_internal_tx(WIFI_IF_STA, f, len); l2PktSta++;
  return ESP_OK;
}

// STA 侧收包（上级 → 客户端 / ESP32 自己）
esp_err_t onStaRx(void *buf, uint16_t len, void *eb) {
  if (!bridgeActive || len < 14) return ESP_OK;
  uint8_t* f = (uint8_t*)buf;
  uint16_t et = l2Rd16(f + 12);
  bool bcast = (f[0] == 0xFF && f[1] == 0xFF && f[2] == 0xFF &&
                f[3] == 0xFF && f[4] == 0xFF && f[5] == 0xFF);
  l2PktSta++;
  if (et == 0x0806 && len >= 14 + 28) {
    if (l2Rd16(f + 20) == 1) l2NatLearn(l2Rd32(f + 28), f + 22);
    uint8_t cmac[6];
    if (l2NatFind(l2Rd32(f + 38), cmac)) {
      memcpy(f, cmac, 6);
      esp_wifi_internal_tx(WIFI_IF_AP, f, len); l2PktAp++;
    } else if (bcast) {
      esp_wifi_internal_tx(WIFI_IF_AP, f, len); l2PktAp++;
    }
    return ESP_OK;
  }
  if (et != 0x0800 || len < 14 + 20) {
    if (bcast && l2StaNetif) esp_netif_receive(l2StaNetif, buf, len, eb);
    return ESP_OK;
  }
  int ihl = (f[14] & 0x0F) * 4;
  if (ihl < 20 || len < 14 + ihl) { l2PktDrop++; return ESP_OK; }
  uint8_t* ip = f + 14;
  uint8_t myIp[4] = { apIP[0], apIP[1], apIP[2], apIP[3] };
  uint32_t dstIp = l2Rd32(ip + 16);
  if (memcmp(ip + 16, myIp, 4) == 0) {
    // 发给本板管理 IP 的包（正常情况下 WebServer 走 AP netif，这里仅兜底）
    if (l2ApNetif) { esp_netif_receive(l2ApNetif, buf, len, eb); l2PktLocal++; }
    return ESP_OK;
  }
  uint8_t cmac[6];
  if (l2NatFind(dstIp, cmac)) {
    memcpy(f, cmac, 6);
    esp_wifi_internal_tx(WIFI_IF_AP, f, len); l2PktAp++;
    return ESP_OK;
  }
  // 广播/组播：先转发到 AP（内部会拷贝 buffer，不释放 eb），再投给 STA lwIP 维持 DHCP
  if (bcast || dstIp == 0xFFFFFFFFUL || (ip[16] & 0xF0) == 0xE0) {
    esp_wifi_internal_tx(WIFI_IF_AP, f, len); l2PktAp++;
    if (l2StaNetif) esp_netif_receive(l2StaNetif, buf, len, eb);
    return ESP_OK;
  }
  // STA 自己 DHCP 的广播/单播回应（目的 MAC 是 staMac）
  if (l2StaNetif && !memcmp(f, staMac, 6)) {
    esp_netif_receive(l2StaNetif, buf, len, eb); l2PktLocal++;
    return ESP_OK;
  }
  l2PktDrop++;
  return ESP_OK;
}

void bridgeEnter() {
  if (bridgeActive || WiFi.status() != WL_CONNECTED) return;
  IPAddress lip = WiFi.localIP(), gw = WiFi.gatewayIP(), mask = WiFi.subnetMask();
  if (!gw[0] || !lip[0]) { logf("[CP] L2桥：无上级 IP/网关，暂不启用\n"); return; }
  l2StaNetif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  l2ApNetif  = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (!l2StaNetif || !l2ApNetif) { logf("[CP] L2桥：netif 句柄缺失，暂不启用\n"); return; }
  esp_wifi_get_mac(WIFI_IF_STA, staMac);
  // 在上级同网段挑一个管理 IP（网关段 .254，与 STA 自身 IP 冲突则用 .253）
  uint8_t host = 254;
  if (lip[0] == gw[0] && lip[1] == gw[1] && lip[2] == gw[2] && lip[3] == host) host = 253;
  apIP = IPAddress(gw[0], gw[1], gw[2], host);
  esp_err_t e = esp_netif_dhcps_stop(l2ApNetif);
  if (e && e != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)
    logf("[CP] L2桥：停 AP DHCP 返回 %d\n", (int)e);
  esp_netif_ip_info_t info;
  memset(&info, 0, sizeof(info));
  info.ip.addr      = l2Ip4(gw[0], gw[1], gw[2], host);
  info.gw.addr      = l2Ip4(gw[0], gw[1], gw[2], gw[3]);
  info.netmask.addr = l2Ip4(mask[0], mask[1], mask[2], mask[3]);
  esp_netif_set_ip_info(l2ApNetif, &info);
  l2NatReset();
  seedResetAll();
  esp_wifi_internal_reg_rxcb(WIFI_IF_AP,  onApRx);
  esp_wifi_internal_reg_rxcb(WIFI_IF_STA, onStaRx);
  bridgeActive = true;
  logf("[CP] ★ L2 透明桥已启用（无 NAPT）| 门户=http://%s | 上级网关=%s | STA MAC=%02x:%02x:%02x:%02x:%02x:%02x\n",
       apIP.toString().c_str(), gw.toString().c_str(),
       staMac[0], staMac[1], staMac[2], staMac[3], staMac[4], staMac[5]);
}
void bridgeLeave() {
  if (!bridgeActive) return;
  bridgeActive = false;
  esp_wifi_internal_reg_rxcb(WIFI_IF_AP,  nullptr);
  esp_wifi_internal_reg_rxcb(WIFI_IF_STA, nullptr);
  l2NatReset();
  apIP = IPAddress(192, 168, 4, 1);
  if (l2ApNetif) {
    esp_netif_ip_info_t info;
    memset(&info, 0, sizeof(info));
    info.ip.addr = l2Ip4(192, 168, 4, 1);
    info.gw.addr = info.ip.addr;
    info.netmask.addr = l2Ip4(255, 255, 255, 0);
    esp_netif_set_ip_info(l2ApNetif, &info);
    esp_err_t e = esp_netif_dhcps_start(l2ApNetif);
    if (e && e != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)
      logf("[CP] L2桥：恢复 AP DHCP 返回 %d\n", (int)e);
  }
  logf("[CP] 已退回配网态：AP=%s + DHCP（桥接包 AP=%u STA=%u 本地=%u 丢弃=%u）\n",
       apIP.toString().c_str(), (unsigned)l2PktAp, (unsigned)l2PktSta,
       (unsigned)l2PktLocal, (unsigned)l2PktDrop);
}

// ---------- NVS 读写 ----------
void loadConfig() {
  prefs.begin("portal", false);
  usingSaved = prefs.getBool("cfg", false);
  if (usingSaved) {
    effUrl     = prefs.getString("url",   String(TARGET_URL));
    effAp      = prefs.getString("ap",    String(AP_SSID));
    effSta     = prefs.getString("sta",   String(STA_SSID));
    effPass    = prefs.getString("pass",  String(STA_PASS));
    cloudUrl   = prefs.getString("curl",  String(CLOUD_URL_DEFAULT));
    cloudAllow = prefs.getString("call",  "");
    cloudBlock = prefs.getString("cblk",  "");
    otaUrl     = prefs.getString("fwu",   "");
    otaVersion = prefs.getString("fwv",   "");
    otaSkipVersion = prefs.getString("osk", "");
  } else {
    effUrl = TARGET_URL; effAp = AP_SSID; effSta = STA_SSID; effPass = STA_PASS;
    cloudUrl = CLOUD_URL_DEFAULT; cloudAllow = ""; cloudBlock = "";
    otaUrl = ""; otaVersion = ""; otaSkipVersion = "";
  }
  prefs.end();
  if (!effAp.length()) effAp = AP_SSID;
  publishCloudLists();   // 启动时把持久化的云控名单发布到热路径快照
}
void saveConfig(const String& u, const String& ap, const String& sta, const String& p) {
  prefs.begin("portal", false);
  prefs.putBool("cfg", true);
  prefs.putString("url",   u);
  prefs.putString("ap",    ap);
  prefs.putString("sta",   sta);
  prefs.putString("pass",  p);
  prefs.putString("curl",  cloudUrl);
  prefs.putString("call",  cloudAllow);
  prefs.putString("cblk",  cloudBlock);
  prefs.end();
  effUrl = u; effAp = ap; effSta = sta; effPass = p; usingSaved = true;
}
// 云控拉取成功后落盘名单与跳转网址缓存（不触碰 WiFi 配置）
void saveCloudConfig() {
  prefs.begin("portal", false);
  prefs.putBool("cfg", true);
  prefs.putString("url",   effUrl);
  prefs.putString("curl",  cloudUrl);
  prefs.putString("call",  cloudAllow);
  prefs.putString("cblk",  cloudBlock);
  prefs.putString("fwu",   otaUrl);
  prefs.putString("fwv",   otaVersion);
  prefs.putString("osk",   otaSkipVersion);
  prefs.end();
}
void clearConfig() {
  prefs.begin("portal", false);
  prefs.clear();
  prefs.end();
  usingSaved = false;
  effUrl = TARGET_URL; effAp = AP_SSID; effSta = STA_SSID; effPass = STA_PASS;
  cloudUrl = CLOUD_URL_DEFAULT; cloudAllow = ""; cloudBlock = "";
  otaUrl = ""; otaVersion = ""; otaSkipVersion = "";
  otaPromptPending = false; otaAutoAt = 0;
  publishCloudLists();
}

// ===================== Web 界面 =====================
// 前向声明：下列函数在本文件后部定义，但被前面的 handler / 串口命令调用，
// 先声明以免编译报「未声明」。
const char* encShort(uint8_t e);
String cfgPanel(const String& msg);
void forceUplinkRetry();
void uplinkLog(const char* tag);

// 共享样式（深色、移动端优先、无外部资源；CNA 迷你浏览器常禁 JS，所以纯 HTML 也能用）
const char CSS[] = R"rawliteral(
<style>body{margin:0;padding:18px;background:#0f172a;color:#e2e8f0;
font-family:-apple-system,"PingFang SC","Microsoft YaHei",sans-serif}
.w{max-width:480px;margin:0 auto}.card{background:rgba(255,255,255,.06);
border-radius:16px;padding:22px;margin-bottom:16px}
h1{font-size:22px;margin:0 0 6px}h2{font-size:16px;margin:18px 0 8px;color:#94a3b8}
.st{display:inline-block;padding:4px 10px;border-radius:999px;font-size:13px;font-weight:700}
.ok{background:#064e3b;color:#6ee7b7}.no{background:#7f1d1d;color:#fca5a5}
.btns{display:flex;flex-direction:column;gap:12px;margin-top:18px}
a.btn,button.btn{display:block;text-align:center;padding:15px;border-radius:12px;
background:#38bdf8;color:#06263a;font-weight:700;font-size:17px;text-decoration:none;
border:0;width:100%;box-sizing:border-box;cursor:pointer}
a.btn.sec,button.btn.sec{background:#1e293b;color:#cbd5e1}
a.btn.warn,button.btn.warn{background:#7f1d1d;color:#fecaca}
label{display:block;margin:12px 0 5px;font-size:13px;color:#94a3b8}
input,select{width:100%;box-sizing:border-box;padding:11px;border-radius:8px;
border:1px solid #334155;background:#1e293b;color:#fff;font-size:15px}
.m{padding:10px;border-radius:8px;background:#134e4a;color:#99f6e4;font-size:13px;margin-bottom:12px}
.s{margin-top:14px;padding:10px;border-radius:8px;background:#1e293b;font-size:12px;color:#94a3b8;line-height:1.7}
pre{white-space:pre-wrap;word-break:break-all;background:#020617;color:#86efac;
padding:12px;border-radius:10px;font-size:12px;max-height:60vh;overflow:auto}
.wifi{display:flex;align-items:center;justify-content:space-between;gap:10px;
padding:11px;border-radius:10px;background:#1e293b;margin-bottom:8px}
.wifi a{flex:1;color:#e2e8f0;text-decoration:none;font-size:15px}
.wifi .sig{color:#94a3b8;font-size:13px;white-space:nowrap}
/* 设置页：左侧板块导航 + 右侧设置项 */
.cfg{display:flex;gap:14px;align-items:flex-start}
.cfg aside{flex:0 0 92px;display:flex;flex-direction:column;gap:6px}
.cfg aside a{display:block;padding:11px 6px;border-radius:10px;text-align:center;
font-size:13px;color:#94a3b8;text-decoration:none;background:#1e293b;border:1px solid transparent}
.cfg aside a.on{background:#0ea5e9;color:#04222f;font-weight:700;border-color:#38bdf8}
.cfg section{flex:1;min-width:0}
.tab{display:none}.tab.on{display:block}
.kv{font-size:13px;color:#94a3b8;line-height:1.9;word-break:break-all}
.kv b{color:#e2e8f0}
.idbox{font-family:ui-monospace,Menlo,Consolas,monospace;font-size:15px;letter-spacing:.05em;
background:#020617;color:#7dd3fc;padding:12px;border-radius:10px;margin:8px 0;user-select:all}
.dot{display:inline-block;width:8px;height:8px;border-radius:50%;margin-right:6px}
</style>)rawliteral";

// 设置浮窗样式：自包含，首页与独立设置页共用；无外部字体/图标请求。
const char CFG_CSS[] = R"rawliteral(
<style>
.ov{display:none;position:fixed;inset:0;z-index:20;align-items:center;justify-content:center;padding:20px;background:rgba(5,8,22,.64);-webkit-backdrop-filter:blur(14px);backdrop-filter:blur(14px)}
.ov.on{display:flex}
.panel{width:min(560px,100%);max-height:86vh;overflow:auto;background:linear-gradient(155deg,rgba(34,40,72,.97),rgba(13,16,34,.98));border:1px solid rgba(160,180,255,.2);border-radius:20px;box-shadow:0 32px 90px rgba(0,0,0,.6),inset 0 1px 0 rgba(255,255,255,.07);transform:translateY(16px) scale(.985);opacity:0;transition:transform .24s ease,opacity .24s ease}
.ov.on .panel{transform:none;opacity:1}
.ph{display:flex;align-items:center;justify-content:space-between;padding:20px 22px 12px}
.ph h1{margin:0;font-size:20px;font-weight:600;letter-spacing:.06em;color:#eef1ff}
.x{width:30px;height:30px;border:1px solid rgba(255,255,255,.16);border-radius:50%;background:rgba(255,255,255,.05);color:#c7d0f5;font-size:17px;line-height:1;cursor:pointer}
.tabs{display:flex;gap:6px;padding:0 22px 16px;border-bottom:1px solid rgba(255,255,255,.08)}
.tabs a{flex:1;text-align:center;padding:9px 4px;border-radius:9px;color:#9aa4d4;font-size:13px;text-decoration:none;white-space:nowrap}
.tabs a.on{background:rgba(130,150,255,.18);color:#e6ecff;box-shadow:inset 0 0 0 1px rgba(160,180,255,.25)}
.pb{padding:18px 22px 22px}
.tab{display:none}.tab.on{display:block}
label{display:block;margin:0 0 7px;font-size:12px;color:#9aa4d4;letter-spacing:.04em}
input,select{width:100%;box-sizing:border-box;padding:11px 12px;border-radius:10px;border:1px solid rgba(160,180,255,.2);background:rgba(4,8,22,.5);color:#eef1ff;font-size:14px;outline:none}
input:focus{border-color:rgba(160,180,255,.55)}
.f{margin-bottom:16px}
.btns{display:flex;flex-wrap:wrap;gap:10px;margin-top:16px}
.btn{flex:1;min-width:110px;text-align:center;padding:11px 14px;border-radius:10px;border:1px solid transparent;background:linear-gradient(135deg,#6d84ff,#8a6cff);color:#fff;font-size:14px;font-weight:600;text-decoration:none;cursor:pointer}
.btn.sec{background:rgba(255,255,255,.06);border-color:rgba(160,180,255,.2);color:#cdd5f5}
.btn.warn{background:rgba(190,60,60,.22);border-color:rgba(255,120,120,.3);color:#ffc4c4}
.kv{font-size:13px;color:#9aa4d4;line-height:1.9;word-break:break-all}
.kv b{color:#e6ecff;font-weight:600}
.wifi{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:10px 12px;border-radius:10px;background:rgba(255,255,255,.05);margin-bottom:7px}
.wifi a{flex:1;color:#e6ecff;text-decoration:none;font-size:14px}
.wifi .sig{color:#8792c4;font-size:12px;white-space:nowrap}
.idbox{font-family:ui-monospace,Menlo,Consolas,monospace;font-size:14px;letter-spacing:.06em;background:rgba(4,8,22,.55);color:#8fd3ff;padding:11px;border-radius:10px;margin:6px 0 4px;user-select:all}
.m{padding:10px 12px;border-radius:10px;background:rgba(30,160,140,.16);color:#8ff0dc;font-size:13px;margin-bottom:14px}
body.cfgpage{margin:0;padding:20px;min-height:100vh;background:radial-gradient(1200px 800px at 70% 30%,#1d2248 0%,#0b0d1b 65%,#070912 100%);font-family:-apple-system,BlinkMacSystemFont,"Segoe UI","PingFang SC","Microsoft YaHei",sans-serif;color:#eef1ff}
body.cfgpage .ov{display:flex}
body.cfgpage .panel{transform:none;opacity:1}
@media(max-width:520px){.panel{max-height:92vh;border-radius:16px}.ph,.pb{padding-left:16px;padding-right:16px}.tabs{padding-left:16px;padding-right:16px}}
</style>
)rawliteral";

String pageWrap(const String& title, const String& body) {
  String s = F("<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">");
  s += F("<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
  s += F("<title>"); s += title; s += F("</title>");
  s += CSS; s += F("</head><body><div class=\"w\">");
  s += body;
  s += F("</div></body></html>");
  return s;
}
// 首页：游戏启动器风格（左上问候 / 右上齿轮 / 右下按钮），背景纯内联 SVG，零额外请求
void handleRoot() {
  // 客户端真的打开了门户 → 结束播种（转入正常转发），并顺手学习它的探测域名 Host
  seedMarkVisited(web.client().remoteIP());
  String s = F("<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1,viewport-fit=cover\">"
    "<title>通往外部世界</title><style>"
    "*{box-sizing:border-box}html,body{margin:0;height:100%;overflow:hidden}"
    "body{background:#0b0d1b;color:#eef1ff;font-family:-apple-system,BlinkMacSystemFont,\"Segoe UI\",\"PingFang SC\",\"Microsoft YaHei\",sans-serif}"
    ".bg{position:fixed;inset:0;width:100%;height:100%;z-index:0}"
    ".ui{position:relative;z-index:1;height:100%;display:flex;flex-direction:column;justify-content:space-between;padding:clamp(24px,5vw,56px)}"
    ".top{display:flex;justify-content:space-between;align-items:flex-start}"
    ".eyebrow{font-size:11px;letter-spacing:.28em;color:#9aa4d4;opacity:.75;margin:0 0 10px}"
    ".greet{font-size:clamp(38px,7vw,68px);font-weight:500;letter-spacing:.04em;margin:0;line-height:1.1}"
    ".sub{margin:12px 0 0;font-size:13px;color:#9aa4d4;letter-spacing:.06em}"
    ".gear{position:relative}"
    ".gbtn{width:38px;height:38px;border:1px solid rgba(255,255,255,.16);border-radius:50%;background:rgba(255,255,255,.05);color:#dfe4ff;display:flex;align-items:center;justify-content:center;cursor:pointer}"
    ".gbtn:hover{background:rgba(255,255,255,.12)}"
    ".menu{display:none;position:absolute;right:0;top:46px;min-width:112px;background:rgba(16,19,38,.94);border:1px solid rgba(255,255,255,.14);border-radius:10px;padding:6px}"
    ".menu.on{display:block}.menu a{display:block;padding:9px 12px;color:#e4e8ff;text-decoration:none;font-size:13px;border-radius:6px}"
    ".menu a:hover{background:rgba(255,255,255,.09)}"
    ".bottom{display:flex;justify-content:space-between;align-items:flex-end;gap:16px}"
    ".meta{font-size:11px;color:#8d97c8;opacity:.7;letter-spacing:.05em;line-height:1.8}"
    ".enter{min-width:220px;height:56px;padding:0 30px;border:1px solid rgba(190,205,255,.42);border-radius:10px;background:rgba(122,144,255,.14);color:#f2f5ff;font-size:16px;font-weight:500;letter-spacing:.12em;cursor:pointer;transition:background .2s,transform .2s}"
    ".enter:hover{background:rgba(138,160,255,.28);transform:translateY(-2px)}"
    ".enter.off{opacity:.5;cursor:not-allowed;border-color:rgba(255,255,255,.12);background:rgba(255,255,255,.05)}"
    ".enter.off:hover{background:rgba(255,255,255,.05);transform:none}"
    ".notice{position:absolute;left:0;right:0;bottom:calc(clamp(24px,5vw,56px) + 74px);text-align:center;"
    "font-size:13px;color:#fbbf24;letter-spacing:.04em;padding:0 16px}"
    ".curtain{display:none;position:fixed;inset:0;z-index:9;background:rgba(8,10,24,.94);align-items:center;justify-content:center;flex-direction:column}"
    ".curtain.on{display:flex}.curtain p{font-size:clamp(22px,4vw,32px);letter-spacing:.16em;font-weight:500}"
    ".bar{width:120px;height:2px;background:rgba(255,255,255,.16);margin-top:22px;overflow:hidden;border-radius:2px}"
    ".bar i{display:block;width:45%;height:100%;background:#a8b8ff;animation:glide 1.1s ease-in-out infinite}"
    "@keyframes glide{0%{transform:translateX(-100%)}100%{transform:translateX(320%)}}"
    "</style>");
  s += CFG_CSS;
  s += F("</head><body>");
  // 内联矢量背景：深空 + 传送门光环 + 远山剪影 + 星点，约 1KB，无图片请求、不拖累加载
  s += F("<svg class=\"bg\" viewBox=\"0 0 1440 900\" preserveAspectRatio=\"xMidYMid slice\" aria-hidden=\"true\">"
    "<defs><radialGradient id=\"g\" cx=\"72%\" cy=\"48%\" r=\"55%\">"
    "<stop offset=\"0\" stop-color=\"#2a2f68\"/><stop offset=\"0.5\" stop-color=\"#151838\"/><stop offset=\"1\" stop-color=\"#0b0d1b\"/>"
    "</radialGradient><radialGradient id=\"p\" cx=\"50%\" cy=\"50%\" r=\"50%\">"
    "<stop offset=\"0\" stop-color=\"#c7d2ff\" stop-opacity=\"0.55\"/><stop offset=\"0.45\" stop-color=\"#7d8dff\" stop-opacity=\"0.22\"/><stop offset=\"1\" stop-color=\"#4b56b8\" stop-opacity=\"0\"/>"
    "</radialGradient></defs>"
    "<rect width=\"1440\" height=\"900\" fill=\"url(#g)\"/>"
    "<circle cx=\"1040\" cy=\"430\" r=\"300\" fill=\"url(#p)\"/>"
    "<circle cx=\"1040\" cy=\"430\" r=\"168\" fill=\"none\" stroke=\"#b9c6ff\" stroke-opacity=\"0.32\" stroke-width=\"1\"/>"
    "<circle cx=\"1040\" cy=\"430\" r=\"196\" fill=\"none\" stroke=\"#b9c6ff\" stroke-opacity=\"0.14\" stroke-width=\"1\" stroke-dasharray=\"4 10\"/>"
    "<circle cx=\"1040\" cy=\"430\" r=\"228\" fill=\"none\" stroke=\"#b9c6ff\" stroke-opacity=\"0.08\" stroke-width=\"1\"/>"
    "<path d=\"M0 760 L220 690 L430 745 L680 650 L900 720 L1160 640 L1440 730 L1440 900 L0 900 Z\" fill=\"#0c0e22\" fill-opacity=\"0.85\"/>"
    "<path d=\"M0 820 L300 770 L620 815 L960 745 L1240 800 L1440 770 L1440 900 L0 900 Z\" fill=\"#080a18\"/>"
    "<g fill=\"#e6ebff\" fill-opacity=\"0.55\"><circle cx=\"180\" cy=\"140\" r=\"1.3\"/><circle cx=\"360\" cy=\"90\" r=\"1\"/><circle cx=\"520\" cy=\"230\" r=\"1.5\"/><circle cx=\"760\" cy=\"120\" r=\"1\"/><circle cx=\"1260\" cy=\"180\" r=\"1.4\"/><circle cx=\"1330\" cy=\"330\" r=\"1\"/><circle cx=\"90\" cy=\"380\" r=\"1.1\"/><circle cx=\"680\" cy=\"390\" r=\"1\"/></g>"
    "</svg>");
  s += F("<div class=\"ui\"><div class=\"top\"><div>"
         "<p class=\"eyebrow\">WELCOME, TRAVELER</p>"
         "<h1 class=\"greet\" id=\"greet\">你好</h1>"
         "<p class=\"sub\">外界已近在咫尺</p>"
         "</div><div class=\"gear\">"
         "<button class=\"gbtn\" type=\"button\" id=\"gb\" aria-label=\"设置\">"
         "<svg width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"1.7\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
         "<circle cx=\"12\" cy=\"12\" r=\"3.2\"/>"
         "<path d=\"M19.4 15a1.6 1.6 0 0 0 .32 1.77l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.6 1.6 0 0 0-1.77-.32 1.6 1.6 0 0 0-.97 1.47V21a2 2 0 1 1-4 0v-.06a1.6 1.6 0 0 0-.97-1.47 1.6 1.6 0 0 0-1.77.32l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.6 1.6 0 0 0 .32-1.77 1.6 1.6 0 0 0-1.47-.97H3a2 2 0 1 1 0-4h.06a1.6 1.6 0 0 0 1.47-.97 1.6 1.6 0 0 0-.32-1.77l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.6 1.6 0 0 0 1.77.32H9a1.6 1.6 0 0 0 .97-1.47V3a2 2 0 1 1 4 0v.06a1.6 1.6 0 0 0 .97 1.47 1.6 1.6 0 0 0 1.77-.32l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.6 1.6 0 0 0-.32 1.77V9a1.6 1.6 0 0 0 1.47.97H21a2 2 0 1 1 0 4h-.06a1.6 1.6 0 0 0-1.47.97z\"/>"
         "</svg></button>"
         "</div></div>"
         "<div class=\"bottom\"><div class=\"meta\">");
  s += hasUplink ? F("上级网络 · 已连接<br>") : F("上级网络 · 未连接<br>");
  s += F("使用权 "); s += cloudAuthorized ? F("已授权") : F("未授权");
  s += F("<br>"); s += htmlEscape(effAp);
  s += F("</div><div style=\"flex:1;display:flex;flex-direction:column;align-items:flex-end;gap:10px\">");
  if (!cloudAuthorized)
    s += F("<div class=\"notice\">暂无使用权，请联系管理员为本设备分配使用权。</div>");
  s += F("<button class=\"enter"); s += cloudAuthorized ? F("") : F(" off");
  s += F("\" type=\"button\" id=\"go\">通往外部世界</button></div></div>"
         "<div class=\"curtain\" id=\"cv\"><p>正在前往异世界...</p><div class=\"bar\"><i></i></div></div>"
         "<div class=\"ov\" id=\"ov\">");
  s += cfgPanel("");
  s += F("</div>");
  if (otaPromptPending) {
    s += F("<div class=\"ov on\" id=\"ovu\"><div class=\"panel\" style=\"max-width:380px\">"
           "<div class=\"ph\"><h1>发现新版本</h1></div><div class=\"pb\">"
           "<div class=\"kv\">固件版本：<b>");
    s += htmlEscape(otaVersion);
    s += F("</b></div><div class=\"btns\">"
           "<form method=\"post\" action=\"/ota\" style=\"display:contents\"><button class=\"btn\" type=\"submit\">确认</button></form>"
           "<form method=\"post\" action=\"/otaskip\" style=\"display:contents\"><button class=\"btn sec\" type=\"submit\">取消</button></form>"
           "</div></div></div></div>");
  }
  s += F("<script>"
         "var h=new Date().getHours();"
         "document.getElementById('greet').textContent=h<6?'夜深了':h<11?'早上好':h<14?'中午好':h<18?'下午好':'晚上好';"
         "document.getElementById('gb').onclick=function(){window.cfgShow()};"
         "var auth="); s += cloudAuthorized ? F("1") : F("0");
  s += F(";document.getElementById('go').onclick=function(){"
         "if(!auth){alert('暂无使用权，请联系管理员为本设备分配使用权。');return;}"
         "document.getElementById('cv').classList.add('on');setTimeout(function(){location.href='/go'},900)};"
         "</script></body></html>");
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "text/html; charset=utf-8", s);
}

// 放行 + 302 跳转到目标网址（这一步才真正开始放行）
void handleGo() {
  // ★ 服务端强校验：未获云端使用权时一律不放行（防止绕过首页按钮直接访问 /go）
  if (!cloudAuthorized) {
    cloudNeedSync = true;   // 顺带触发一次同步，也许管理员刚刚开通了
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "text/html; charset=utf-8", pageWrap("暂无使用权",
      "<div class=\"card\"><h1 style=\"color:#fbbf24\">暂无使用权</h1>"
      "<p>请联系管理员开通。设备 ID 见"
      "<a href=\"/?t=about\">设置 → 关于本设备</a>。</p>"
      "<div class=\"btns\"><a class=\"btn sec\" href=\"/\">返回首页</a></div></div>"));
    return;
  }
  if (!hasUplink) {
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "text/html; charset=utf-8", pageWrap("未配置上级 WiFi",
      "<div class=\"card\"><h1>无法上网</h1><p>尚未配置上级 WiFi。</p>"
      "<div class=\"btns\"><a class=\"btn sec\" href=\"/?t=net\">去配置</a>"
      "<a class=\"btn sec\" href=\"/\">返回首页</a></div></div>"));
    return;
  }
  if (!unlocked) {
    unlocked = true;
    for (int i = 0; i < DNS_PEND_MAX; i++) dnsPend[i].active = false;
    logf("[CP] >>> 已放行 | 白名单=%s | 黑名单=%s | 上级DNS=%s\n",
         cloudAllow.length() ? cloudAllow.c_str() : "(空=不限制)",
         cloudBlock.length() ? cloudBlock.c_str() : "(空)",
         dnsUpCount ? dnsUp[dnsUpIdx].toString().c_str() : "(无)");
    logf("[CP] 已放行上网；系统探测仍 302 到门户，CNA 弹窗保持不自动关\n");
  }
  logf("[CP] GO 302 -> %s\n", effUrl.c_str());
  web.sendHeader("Location", effUrl.c_str(), true);
  web.sendHeader("Cache-Control", "no-store");
  web.send(302, "text/plain", "");
}

// 各系统连通性探测（captive portal 弹窗的关键）：
//  永远把探测【重定向到门户首页 /】，不返回系统的"标准答案"。
//  系统收不到期望答案 → 始终判定「有门户、尚未认证完成」→ CNA 弹窗保持打开，不会自动关闭。
//  注意：这只影响"系统联网探测"，不影响普通网站放行——放行后正常上网照常走 NAPT。
//  代价（用户已确认接受）：设备状态栏可能显示"无 Internet/需登录"，手机可能询问是否切蜂窝数据。
//  （绝不返回 204/Success/文本标准答案，否则系统判定"已联网"就会自动关掉门户弹窗。）
void probeResponse() {
  // 探测请求打到本板 = 客户端正在做联网检测：标记已见门户（结束播种），并学习这个探针域名。
  seedMarkVisited(web.client().remoteIP());
  learnProbeHost(web.hostHeader(), web.uri());
  // ★ 必须 302 到门户 IP 的【绝对 URL】（XDFWeb 成熟做法：探针一律 302，永不返回 204/标准答案）：
  //   1) 系统/CNA 收到重定向 → 判定「有门户、需登录」→ 弹窗保持，不会自动关。
  //   2) 浏览器跟随 302 后地址栏变成 http://192.168.4.1/，此后 /go /config 等相对请求
  //      都基于板子 IP，不再依赖被劫持的探测域名 —— 否则地址栏停在 www.msftconnecttest.com，
  //      后续请求走 DoH/系统缓存拿到真实 IP，请求到不了板子（表现为"登录页无法加载、无法跳转"）。
  //   历史 HTTP 500 的真因是 seedMux 临界区内堆分配死锁（已修），不是 302 本身。
  String loc = String("http://") + apIP.toString() + F("/");
  web.sendHeader("Location", loc, true);
  web.sendHeader("Cache-Control", "no-store");
  web.send(302, "text/plain", "open portal");
}

// 设置浮窗内容：网络 / 关于本设备
String cfgPanel(const String& msg) {
  String b;
  b += F("<div class=\"panel\"><div class=\"ph\"><h1>设置</h1>"
         "<button class=\"x\" type=\"button\" id=\"cx\" aria-label=\"关闭\">×</button></div>"
         "<div class=\"tabs\">"
         "<a href=\"#net\" class=\"on\" data-t=\"net\">网络</a>"
         "<a href=\"#about\" data-t=\"about\">关于本设备</a></div><div class=\"pb\">");
  if (msg.length()) { b += F("<div class=\"m\">"); b += htmlEscape(msg); b += F("</div>"); }

  b += F("<div class=\"tab on\" id=\"tab-net\">"
         "<form method=\"post\" action=\"/save\"><div class=\"f\"><label>热点名称</label><input name=\"ap\" value=\"");
  b += htmlEscape(effAp);
  b += F("\"></div><div class=\"btns\"><button class=\"btn\" type=\"submit\">保存</button></div></form>"
         "<div class=\"kv\" style=\"margin-top:16px\">");
  b += htmlEscape(effSta.length() ? ("当前上级：" + effSta) : "尚未配置上级 WiFi");
  b += F("</div>");
  if (scanCount > 0) {
    for (int i = 0; i < scanCount; i++) {
      String ssid = scanList[i].ssid;
      if (!ssid.length()) ssid = F("(隐藏网络)");
      b += F("<div class=\"wifi\"><a href=\"/wifiset?ssid=");
      b += htmlEscape(ssid); b += F("\">"); b += htmlEscape(ssid); b += F("</a><span class=\"sig\">");
      b += String((int)scanList[i].rssi); b += F("dBm · Ch"); b += String(scanList[i].ch);
      b += F(" · "); b += encShort(scanList[i].enc); b += F("</span></div>");
    }
    b += F("<div class=\"btns\"><a class=\"btn sec\" href=\"/wifiscan\">重新扫描</a></div>");
  } else {
    b += F("<div class=\"btns\"><a class=\"btn\" href=\"/wifiscan\">扫描附近 WiFi</a></div>");
  }
  b += F("<form method=\"get\" action=\"/wifiset\" style=\"margin-top:16px\">"
         "<div class=\"f\"><label>手动输入</label>"
         "<input name=\"ssid\" maxlength=\"32\" placeholder=\"WiFi 名称\"></div>"
         "<div class=\"btns\"><button class=\"btn sec\" type=\"submit\">输入密码</button></div></form></div>");

  b += F("<div class=\"tab\" id=\"tab-about\"><div class=\"kv\">");
  b += F("芯片：<b>"); b += ESP.getChipModel(); b += F(" rev"); b += String(ESP.getChipRevision()); b += F("</b><br>");
  b += F("软件：<b>"); b += F(FW_VERSION); b += F("</b><br>");
  b += F("CPU：<b>"); b += String(ESP.getChipCores()); b += F(" 核 / "); b += String(ESP.getCpuFreqMHz()); b += F(" MHz</b><br>");
  b += F("存储：<b>"); b += String(ESP.getFlashChipSize() / (1024 * 1024)); b += F(" MB</b><br>");
  b += F("内存：<b>"); b += String(ESP.getFreeHeap() / 1024); b += F(" KB</b></div>");
  b += F("<label style=\"margin-top:14px\">设备 ID</label><div class=\"idbox\">"); b += deviceId; b += F("</div>");
  b += F("<div class=\"btns\">");
  if (otaUrl.length()) b += F("<form method=\"post\" action=\"/ota\" style=\"display:contents\"><button class=\"btn sec\" type=\"submit\">升级固件</button></form>");
  b += F("<a class=\"btn sec\" href=\"/logs\">日志</a>"
         "<form method=\"post\" action=\"/reboot\" style=\"display:contents\"><button class=\"btn sec\" type=\"submit\">重启</button></form>");
  if (unlocked) b += F("<form method=\"post\" action=\"/lock\" style=\"display:contents\"><button class=\"btn sec\" type=\"submit\">锁回门户</button></form>");
  b += F("<form method=\"post\" action=\"/reset\" style=\"display:contents\"><button class=\"btn warn\" type=\"submit\">恢复出厂</button></form>");
  b += F("</div></div></div>");

  b += F("<script>(function(){var ov=document.getElementById('ov'),"
         "as=document.querySelectorAll('.tabs a'),ts=document.querySelectorAll('.tab'),"
         "x=document.getElementById('cx');"
         "function tab(t){as.forEach(function(a){a.classList.toggle('on',a.dataset.t===t)});"
         "ts.forEach(function(d){d.classList.toggle('on',d.id==='tab-'+t)})}"
         "window.cfgShow=function(t){if(ov)ov.classList.add('on');if(t)tab(t)};"
         "window.cfgHide=function(){if(ov)ov.classList.remove('on')};"
         "as.forEach(function(a){a.onclick=function(e){e.preventDefault();tab(a.dataset.t)}});"
         "if(x)x.onclick=function(){if(document.body.classList.contains('cfgpage'))location.href='/';else window.cfgHide()};"
         "if(ov)ov.onclick=function(e){if(e.target===ov)window.cfgHide()};"
         "document.addEventListener('keydown',function(e){if(e.key==='Escape')window.cfgHide()});"
         "var m=location.search.match(/[?&]t=([^&]+)/);if(m)window.cfgShow(decodeURIComponent(m[1]));"
         "})();</script>");
  return b;
}

void handleConfig(const String& msg) {
  String s = F("<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
               "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1,viewport-fit=cover\">"
               "<title>设置</title>");
  s += CFG_CSS;
  s += F("</head><body class=\"cfgpage\"><div class=\"ov\" id=\"ov\">");
  s += cfgPanel(msg);
  s += F("</div></body></html>");
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "text/html; charset=utf-8", s);
}

// 加密方式简写
const char* encShort(uint8_t e) {
  switch (e) {
    case WIFI_AUTH_OPEN:           return "开放";
    case WIFI_AUTH_WEP:            return "WEP";
    case WIFI_AUTH_WPA_PSK:        return "WPA";
    case WIFI_AUTH_WPA2_PSK:       return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:   return "WPA/WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE:return "WPA2-EAP";
    case WIFI_AUTH_WPA3_PSK:       return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:  return "WPA2/3";
    default:                       return "?";
  }
}

// 触发一次 WiFi 扫描并缓存结果，然后回设置页
void handleWifiScan() {
  scanCount = 0; lastScanMs = millis();
  logf("[CFG] 扫描附近 2.4G WiFi（约 2~4 秒）...\n");
  int16_t n = WiFi.scanNetworks(false, true);   // 同步、显示隐藏网络
  if (n < 0) { logf("[CFG] 扫描失败 code=%d\n", n); }
  else {
    for (int16_t i = 0; i < n && scanCount < SCAN_MAX; i++) {
      scanList[scanCount].ssid = WiFi.SSID(i);
      scanList[scanCount].rssi = WiFi.RSSI(i);
      scanList[scanCount].ch   = (uint8_t)WiFi.channel(i);
      scanList[scanCount].enc  = (uint8_t)WiFi.encryptionType(i);
      const uint8_t* b = WiFi.BSSID(i);
      if (b) memcpy(scanList[scanCount].bssid, b, 6);
      else   memset(scanList[scanCount].bssid, 0, 6);
      scanCount++;
    }
    WiFi.scanDelete();
    logf("[CFG] 扫描到 %d 个 AP\n", scanCount);
  }
  web.sendHeader("Location", "/?t=net", true);
  web.sendHeader("Cache-Control", "no-store");
  web.send(302, "text/plain", "");
}

// 选中的 WiFi：填密码页
void handleWifiSet() {
  String ssid = web.arg("ssid");
  String b;
  b += F("<div class=\"card\"><h1>连接 WiFi</h1>");
  b += F("<p style=\"color:#94a3b8\">将要连接：<b>"); b += htmlEscape(ssid); b += F("</b></p>");
  b += F("<form method=\"post\" action=\"/wifisave\">");
  b += F("<input type=\"hidden\" name=\"ssid\" value=\""); b += htmlEscape(ssid); b += F("\">");
  b += F("<label>WiFi 密码（开放网络留空）</label><input name=\"pass\" type=\"password\" placeholder=\"输入密码\">");
  b += F("<button class=\"btn\" type=\"submit\">保存并连接</button></form>");
  b += F("<div class=\"btns\"><a class=\"btn sec\" href=\"/?t=net\">返回设置</a>");
  b += F("<a class=\"btn sec\" href=\"/wifiscan\">重新扫描</a></div></div>");
  b += F("<div class=\"s\">ESP32 只支持 2.4G；若是 5G/双频合一网络会连不上。<br>");
  b += F("<b>只有连接成功才会保存配置</b>；密码错误会直接在本页提示，不会保存错误密码。</div>");
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "text/html; charset=utf-8", pageWrap("连接 WiFi", b));
}

// 保存 WiFi 凭据：先【只发起连接、不落盘】，结果交给 /wifiresult 判定
// （密码错就直接回配网界面报错，绝不留错误密码让后台反复重连把 AP 打死）
void handleWifiSave() {
  String ssid = web.arg("ssid"); ssid.trim();
  String pass = web.arg("pass");   // 密码不 trim，首尾空格也算内容
  if (!ssid.length() || !safeField(ssid, 32) || !safeField(pass, 63)) {
    web.sendHeader("Cache-Control", "no-store");
    web.send(400, "text/html; charset=utf-8", pageWrap("参数错误",
      "<div class=\"card\"><p>SSID 或密码含非法字符/超长。</p>"
      "<div class=\"btns\"><a class=\"btn sec\" href=\"/?t=net\">返回设置</a></div></div>"));
    return;
  }
  // 记录本次尝试；先不开自动重连——密码错时只试一次，不让驱动层每 30s 锤 AP 信标（否则「热点又没了」）
  attemptSsid = ssid; attemptPass = pass; attemptStart = millis(); attemptActive = true;
  attemptRetries = 0; attemptSeenCh = 0;
  WiFi.setAutoReconnect(false);
  connectUplink(ssid, pass, 0, nullptr);   // 内部先扫一次定位信道 + 记录 BSSID 再直连，避免 NO_AP_FOUND
  logf("[CFG] 配网尝试：SSID=\"%s\" 密码 %u 位（结果将在配网界面显示）\n",
       ssid.c_str(), (unsigned)pass.length());
  web.sendHeader("Location", "/wifiresult", true);
  web.sendHeader("Cache-Control", "no-store");
  web.send(303, "text/plain", "");
}

// 配网结果页：无 JS，靠 meta refresh 每 2 秒自动刷新本页轮询连接结果
void handleWifiResult() {
  if (!attemptActive) {   // 没有进行中的尝试，直接回设置
    web.sendHeader("Location", "/?t=net", true);
    web.sendHeader("Cache-Control", "no-store");
    web.send(302, "text/plain", "");
    return;
  }
  bool ok = (WiFi.status() == WL_CONNECTED);
  uint32_t elapsed = millis() - attemptStart;
  // 确定性失败（近期出现密码错/找不到 AP 等原因）→ 不必等满超时，提前结束等待。
  // 注意：原因 2（AUTH_EXPIRE）不在此列——那是认证握手超时、多为瞬时失败，走下面的自动重试。
  bool terminal = (millis() - lastDisconnectMs < 4000) &&
    (lastDisconnectReason==202 || lastDisconnectReason==201 ||
     lastDisconnectReason==15  || lastDisconnectReason==204 ||
     lastDisconnectReason==23);

  // AUTH_EXPIRE(2)：AP 没在时限内回应认证请求（上行信号边缘/路由器忙碌），重试常能连上。
  // 自动重试几次：直连已定位信道（不重扫，不打断射频），用尽才判失败。
  if (!ok && !terminal && (millis() - lastDisconnectMs < 4000) &&
      lastDisconnectReason == 2 && attemptRetries < ATTEMPT_RETRY_MAX) {
    attemptRetries++;
    logf("[CFG] 认证超时(AUTH_EXPIRE)，自动重试 %u/%u（此错误多为瞬时，重试常能连上）\n",
         (unsigned)attemptRetries, (unsigned)ATTEMPT_RETRY_MAX);
    connectUplink(attemptSsid, attemptPass, attemptSeenCh, upBssid);
  }

  if (ok) {   // ★ 连上才算配好：落盘 + 切入 L2 透明桥；重连交给受控直连（不驱动层扫描）
    saveConfig(effUrl, effAp, attemptSsid, attemptPass);
    WiFi.setAutoReconnect(false);   // 见文件头说明：驱动层自动重连会全信道扫描挤掉 AP 信标
    hasUplink = true; attemptActive = false;
    bridgeEnter();
    logf("[CFG] 配网成功：SSID=\"%s\" 已保存 | L2桥=%s\n", attemptSsid.c_str(),
         bridgeActive ? "已启用" : "未启用(看日志)");
    String b;
    b += F("<div class=\"card\"><h1 style=\"color:#22c55e\">连接成功</h1>");
    b += F("<p>已连上 <b>"); b += htmlEscape(attemptSsid);
    b += F("</b>，可以上网（L2 直通 "); b += bridgeActive ? F("已启用") : F("未启用，看日志"); b += F("）。</p>");
    b += F("<div class=\"btns\"><a class=\"btn\" href=\"/\">返回首页</a>");
    b += F("<a class=\"btn sec\" href=\"/?t=net\">设置</a></div></div>");
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "text/html; charset=utf-8", pageWrap("连接成功", b));
    return;
  }
  if (terminal || (lastDisconnectReason == 2 && attemptRetries >= ATTEMPT_RETRY_MAX &&
                   millis() - lastDisconnectMs < 4000) || elapsed > 25000) {
    // 失败：不落盘，停掉重连避免锤 AP，回配网界面报错
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
    attemptActive = false;
    String b;
    b += F("<div class=\"card\"><h1 style=\"color:#ef4444\">❌ 连接失败</h1>");
    b += F("<p>没能连上 <b>"); b += htmlEscape(attemptSsid); b += F("</b>。</p>");
    b += F("<p class=\"err\">"); b += provFailHint(lastDisconnectReason); b += F("</p>");
    b += F("<div class=\"btns\"><a class=\"btn\" href=\"/wifiset?ssid=");
    b += urlEncode(attemptSsid); b += F("\">返回重试</a>");
    b += F("<a class=\"btn sec\" href=\"/wifiscan\">重新扫描</a>");
    b += F("<a class=\"btn sec\" href=\"/wififorce\">仍要保存此配置</a>");
    b += F("<a class=\"btn sec\" href=\"/?t=net\">设置</a></div></div>");
    b += F("<div class=\"s\">提示：ESP32 只支持 2.4G；5G / 双频合一网络会连不上。密码区分大小写。<br>");
    b += F("若确实无误但仍连不上（如企业网络/特殊加密），可点「仍要保存此配置」先存着，设备会在后台持续重试。</div>");
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "text/html; charset=utf-8", pageWrap("连接失败", b));
    return;
  }
  // 还在连：等待页面（meta refresh 轮询，无需 JS，兼容 CNA 迷你浏览器）
  String b;
  b += F("<meta http-equiv=\"refresh\" content=\"2\">");
  b += F("<div class=\"card\"><h1>正在连接…</h1>");
  b += F("<p>正在连接 <b>"); b += htmlEscape(attemptSsid);
  b += F("</b>，已等待 "); b += String((unsigned)(elapsed / 1000)); b += F(" 秒…</p>");
  b += F("<p class=\"s\">这是 2.4G 网络，ESP32 不支持 5G。请稍候，页面会自动刷新。</p>");
  b += F("<div class=\"btns\"><a class=\"btn sec\" href=\"/?t=net\">取消</a></div></div>");
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "text/html; charset=utf-8", pageWrap("正在连接", b));
}

// 执意保存：即使当前连不上，也把这次尝试的 SSID/密码落盘，并让设备后台持续重试
void handleWifiForce() {
  if (!attemptActive) {        // 没有进行中的尝试，直接回设置
    web.sendHeader("Location", "/?t=net", true);
    web.sendHeader("Cache-Control", "no-store");
    web.send(302, "text/plain", "");
    return;
  }
  bool ok = (WiFi.status() == WL_CONNECTED);
  if (ok) {                    // 万一这会儿连上了，走正常「连上才算配好」路径
    web.sendHeader("Location", "/wifiresult", true);
    web.sendHeader("Cache-Control", "no-store");
    web.send(302, "text/plain", "");
    return;
  }
  // 落盘（即使没连上），后台由 uplinkTick 受控直连持续重试
  saveConfig(effUrl, effAp, attemptSsid, attemptPass);
  consecAuthFail = 0;
  WiFi.setAutoReconnect(false);  // 后台重试交给 uplinkTick 的受控直连，不驱动层扫描
  uplinkRetryAt = millis() + 30000UL;   // 30s 后受控直连重试一次（带已知信道，不挤 AP）
  attemptActive = false;
  logf("[CFG] 执意保存配置：SSID=\"%s\" 已存盘，设备将在后台持续重试连接\n", attemptSsid.c_str());
  String b;
  b += F("<div class=\"card\"><h1 style=\"color:#22c55e\">✅ 已保存配置</h1>");
  b += F("<p>已保存 <b>"); b += htmlEscape(attemptSsid);
  b += F("</b> 的凭据，但当前尚未连上。设备会在后台持续尝试连接。</p>");
  b += F("<p class=\"err\">未连上原因："); b += provFailHint(lastDisconnectReason); b += F("</p>");
  b += F("<div class=\"btns\"><a class=\"btn\" href=\"/\">返回首页</a>");
  b += F("<a class=\"btn sec\" href=\"/?t=net\">设置</a>");
  b += F("<a class=\"btn sec\" href=\"/logs\">查看日志</a></div></div>");
  b += F("<div class=\"s\">若密码确实错误，后台重试若干次后会自动停重连以保护热点；可到设置页点「重新连接」再试，配置不会丢。</div>");
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "text/html; charset=utf-8", pageWrap("已保存", b));
}

// 配网失败原因中文提示（按 ESP32 wifi_err_reason_t 常见值）
const char* provFailHint(uint8_t r) {
  switch (r) {
    case 202: return "认证失败：密码错误（最常见）。请检查大小写与特殊字符。";
    case 15:  case 204: return "握手超时：密码可能错误，或路由器不支持该加密方式。";
    case 2:   case 23:  return "认证失败：密码错误或 802.1X 企业网络限制。";
    case 201: return "找不到该 WiFi：SSID 不存在 / 离太远 / 这是 5G 或双频合一路由（ESP32 只支持 2.4G）。";
    default:  return "连接超时或未知原因；请确认是 2.4G、信号足够、密码正确。";
  }
}

// 拼 href 查询参数：把 SSID 做最小 URL 编码（空格→%20，保留其它可见字符）
String urlEncode(const String& s) {
  String o;
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == ' ') o += F("%20");
    else if (c == '&' || c == '=' || c == '?' || c == '#' || c == '%' || c == '+')
      { char t[4]; snprintf(t, sizeof(t), "%%%02X", (unsigned char)c); o += t; }
    else o += c;
  }
  return o;
}

// 日志页：实时显示
void handleLogs() {
  String b;
  b += F("<meta http-equiv=\"refresh\" content=\"3\">");
  b += F("<div class=\"card\"><h1>日志</h1>");
  b += F("<p style=\"color:#94a3b8;font-size:13px;margin:0 0 10px\">上行：<b>");
  b += hasUplink ? F("已连接") : F("未连接"); b += F("</b> · 云控：");
  b += cloudOnline ? F("已同步") : F("未同步");
  b += F(" · 每 3 秒自动刷新</p><pre>");
  String snap = logBufSnapshot();
  b += htmlEscape(snap.length() ? snap : String(F("（暂无日志）")));
  b += F("</pre></div>");
  b += F("<div class=\"btns\"><a class=\"btn sec\" href=\"/\">返回首页</a>");
  b += F("<a class=\"btn sec\" href=\"/?t=net\">设置</a></div>");
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "text/html; charset=utf-8", pageWrap("日志", b));
}

// ===================== 云控配置拉取 / OTA =====================
// 轻量 JSON 字段提取：从响应体里找 "key": 后的字符串值（支持转义的简化处理）。
// 不引 ArduinoJSON：省 flash/heap，且云控返回格式固定简单。
static bool jsonGetString(const String& body, const char* key, String& out) {
  String needle = String("\"") + key + "\"";
  int p = body.indexOf(needle);
  if (p < 0) return false;
  p = body.indexOf(':', p + needle.length());
  if (p < 0) return false;
  p++;
  while (p < body.length() && isspace((unsigned char)body[p])) p++;
  if (p >= body.length() || body[p] != '"') {
    // 布尔 / 数字 / null 也当字符串取到分隔符（用于 authorized:true）
    int e = p;
    while (e < body.length() && body[e] != ',' && body[e] != '}' && body[e] != '\n') e++;
    out = body.substring(p, e); out.trim();
    return true;
  }
  p++;
  String val;
  while (p < body.length()) {
    char c = body[p++];
    if (c == '"') break;
    if (c == '\\' && p < body.length()) {
      char n = body[p++];
      if (n == 'n') val += '\n'; else if (n == 'r') val += '\r';
      else if (n == 't') val += '\t'; else val += n;
    } else val += c;
  }
  out = val;
  return true;
}
// 提取布尔：兼容 true / "true" / 1 / "1"
static bool jsonGetBool(const String& body, const char* key, bool def) {
  String v;
  if (!jsonGetString(body, key, v)) return def;
  v.toLowerCase();
  return (v == "true" || v == "1" || v == "yes" || v == "on");
}

void cloudSyncNow(bool manual) {
  if (!cloudUrl.length()) {
    cloudLastError = "未配置云控地址";
    if (manual) logf("[CLOUD] 未配置云控地址，跳过同步\n");
    return;
  }
  if (!hasUplink) {
    cloudLastError = "上级 WiFi 未连接";
    if (manual) logf("[CLOUD] 上级未连接，跳过同步\n");
    return;
  }
  // 拼 ?dev=<ID>&fw=<本机版本>（云端据此显示设备实际固件版本）
  String url = cloudUrl;
  url += (url.indexOf('?') >= 0 ? "&dev=" : "?dev=");
  url += deviceId;
  url += "&fw="; url += FW_VERSION;

  String body;
  int code = -1;
  HTTPClient http;
  WiFiClient plain;
  WiFiClientSecure secure;
  bool https = url.startsWith("https://");
  if (https) { secure.setInsecure(); http.setConnectTimeout(4000); http.setTimeout(6000); if (!http.begin(secure, url)) code = -1; }
  else { http.setConnectTimeout(4000); http.setTimeout(6000); if (!http.begin(plain, url)) code = -1; }
  if (code != -1) {
    code = http.GET();
    if (code == 200) { body = http.getString(); if (body.length() > 4096) body = body.substring(0, 4096); }
    http.end();
  }

  if (code != 200) {
    cloudOnline = false;
    cloudLastError = String("HTTP ") + code + " (" + (https ? "HTTPS" : "HTTP") + ")";
    logf("[CLOUD] 同步失败：%s | 沿用缓存名单（%s）\n", cloudLastError.c_str(),
         cloudAuthorized ? "已授权" : "未授权");
    return;
  }

  // 解析 JSON（失败字段保留旧值，避免云端漏写某字段把配置清空）
  String allow, block, urlNew, ver, fw, fwurl;
  bool auth = jsonGetBool(body, "authorized", cloudAuthorized);
  bool hasAllow = jsonGetString(body, "allow", allow);
  bool hasBlock = jsonGetString(body, "block", block);
  bool hasUrl   = jsonGetString(body, "url",   urlNew);
  jsonGetString(body, "version", ver);
  jsonGetString(body, "fw",      fw);
  jsonGetString(body, "fwurl",   fwurl);
  bool fwforce = jsonGetBool(body, "fwforce", false);

  bool prevAuth = cloudAuthorized;
  cloudAuthorized = auth;
  if (hasAllow) cloudAllow = allow;
  if (hasBlock) cloudBlock = block;
  if (hasUrl && validUrl(urlNew)) effUrl = urlNew;
  publishCloudLists();
  otaVersion = fw;
  if (fwurl.length() && validUrl(fwurl)) otaUrl = fwurl;

  // OTA 策略：强制 → 排队自动升级并重启；非强制 → 首页弹窗由用户确认/取消
  otaPromptPending = false;
  otaAutoAt = 0;
  if (cloudAuthorized && fw.length() && fw != FW_VERSION &&
      fwurl.length() && validUrl(fwurl) && otaSkipVersion != fw) {
    if (fwforce) {
      otaAutoAt = millis() + 3000;
      logf("[OTA] 强制更新已排队：%s -> %s\n", FW_VERSION, fw.c_str());
    } else {
      otaPromptPending = true;
      logf("[OTA] 发现新版本 %s，等待用户确认\n", fw.c_str());
    }
  }

  cloudOnline = true;
  cloudLastSync = millis();
  cloudLastError = "";

  // 授权被撤销 → 立即收回放行（安全：管理员停用设备时马上生效）
  if (prevAuth && !cloudAuthorized && unlocked) {
    unlocked = false; proved = false;
    otaPromptPending = false; otaAutoAt = 0;
    for (int i = 0; i < DNS_PEND_MAX; i++) dnsPend[i].active = false;
    logf("[CLOUD] 使用权已被云端撤销，已锁回门户\n");
  }
  saveCloudConfig();
  logf("[CLOUD] 同步成功 | 使用权=%s | 白名单=%s | 黑名单=%s | 固件=%s%s\n",
       cloudAuthorized ? "已授权" : "未授权",
       cloudAllow.length() ? cloudAllow.c_str() : "(空=不限制)",
       cloudBlock.length() ? cloudBlock.c_str() : "(空)",
       otaVersion.length() ? otaVersion.c_str() : "(未下发)",
       (!prevAuth && cloudAuthorized) ? " | ★刚获授权，已解锁" : "");
  if (!prevAuth && cloudAuthorized)
    logf("[CLOUD] 本设备已获使用权，首页「通往外部世界」按钮现已可用\n");
}

bool otaStart(const String& url) {
  if (!hasUplink) { logf("[OTA] 上级未连接，无法升级\n"); return false; }
  logf("[OTA] 开始下载固件：%s\n", url.c_str());
  HTTPClient http;
  WiFiClient plain;
  WiFiClientSecure secure;
  bool https = url.startsWith("https://");
  if (https) { secure.setInsecure(); http.setConnectTimeout(5000); http.setTimeout(15000); http.begin(secure, url); }
  else { http.setConnectTimeout(5000); http.setTimeout(15000); http.begin(plain, url); }
  int code = http.GET();
  if (code != 200) {
    logf("[OTA] 下载失败 HTTP %d，取消升级\n", code);
    http.end();
    return false;
  }
  int size = http.getSize();
  Stream* stream = http.getStreamPtr();   // 真机签名返回 NetworkClient*，其基类是 Stream
  if (size <= 0 || !stream || !Update.begin(size)) {
    logf("[OTA] 固件大小非法(%d)或 Flash 空间不足，取消升级（错误码 %d）\n", size, (int)Update.getError());
    http.end();
    return false;
  }
  size_t written = Update.writeStream(*stream);
  if ((int)written != size) {
    logf("[OTA] 写入不完整 %u/%d，取消升级\n", (unsigned)written, size);
    Update.abort(); http.end();
    return false;
  }
  if (!Update.end(true)) {
    logf("[OTA] 固件校验失败（错误码 %d），取消升级\n", (int)Update.getError());
    http.end();
    return false;
  }
  http.end();
  logf("[OTA] 固件写入成功（%u 字节），即将重启…\n", (unsigned)written);
  delay(200);
  ESP.restart();
  return true;   // 正常不会走到这里
}

// ===================== DNS 转发核心（已验证稳定）=====================
// dnsUp[] 由 core1（setup / 事件）写、dnsTask(core0) 读；IPAddress 逐字节写有 torn read 风险，
// 用独立临界区保护（不能复用 logMux：那是给 logBuf 的，避免长时间关中断）。
portMUX_TYPE dnsUpMux = portMUX_INITIALIZER_UNLOCKED;
uint16_t dnsId(const uint8_t* p, int n) {
  return n >= 2 ? (uint16_t)((p[0] << 8) | p[1]) : 0;
}
void addUpstream(IPAddress ip) {
  if (uint32_t(ip) == 0) return;
  for (int i = 0; i < dnsUpCount; i++) if (dnsUp[i] == ip) return;
  if (dnsUpCount < DNS_UP_MAX) dnsUp[dnsUpCount++] = ip;
}
void initUpstreamDns() {
  // 先在临界区外取网络 API 的值（lwIP 调用不可在关中断的临界区内做）
  IPAddress d0 = WiFi.dnsIP(0), d1 = WiFi.dnsIP(1), gw = WiFi.gatewayIP();
  portENTER_CRITICAL(&dnsUpMux);
  dnsUpCount = 0; dnsUpIdx = 0;
  addUpstream(d0);
  addUpstream(d1);
  addUpstream(gw);
  addUpstream(IPAddress(223, 5, 5, 5));
  addUpstream(IPAddress(119, 29, 29, 29));
  addUpstream(IPAddress(8, 8, 8, 8));
  portEXIT_CRITICAL(&dnsUpMux);
}
// ★ 转发 socket 只在 dnsTask（core0）内 begin 一次，绝不在 core1/事件回调里调用，
//   也绝不因发送失败或 STA 换 IP 而反复重建。
//   实测根因（2026-11-28 日志 errno=12=ENOMEM）：绑定【具体 STA IP】+ 连续失败时 stop/begin
//   重建，会疯狂 malloc/free 1460B 发送缓冲并新建 lwIP socket/pcb，heap 与 lwIP 资源耗尽，
//   sendto() 持续返回 ENOMEM —— 日志里"转发 socket 已绑"反复刷屏正是重建恶性循环。
//   成熟方案 XDFWeb：独立 upSock 绑 ANY:49152，一次 begin、永不重建，实测稳定。
//   绑 ANY 让 lwIP 按目标地址自动选 STA 口出向（网关/DNS 都在 STA 网段），STA 换 IP 也无需重绑。
void bindUpstream() {
  if (dnsUpBound) return;   // 已绑定：一次成功即锁定，永不重建
  if (dnsOut.begin(49152)) {   // 绑 ANY:49152
    dnsUpBound = true;
    logf("[CP] DNS 转发 socket 就绪（ANY:49152，只初始化一次）\n");
  }
}
void sendDnsToClient(const IPAddress& who, uint16_t port, const uint8_t* buf, int n) {
  dnsIn.beginPacket(who, port);
  dnsIn.write(buf, n);
  dnsIn.endPacket();
}
// 先整包复制再改事务号（早期漏 memcpy 致畸形查询，是「放行了却打不开」的根因）
int buildFwdPacket(const uint8_t* q, int n, uint16_t proxyId, uint8_t* fwd, int fwdCap) {
  if (n < 2 || n > fwdCap) return 0;
  memcpy(fwd, q, n);
  fwd[0] = (uint8_t)(proxyId >> 8);
  fwd[1] = (uint8_t)(proxyId & 0xFF);
  return n;
}
// 从上级应答里提取第一个 A 记录（IPv4）的 IP，返回 a.b.c.d 顺序的 uint32，失败 0
uint32_t extractAnswerA(const uint8_t* p, int n) {
  if (n < 12 || !(p[2] & 0x80)) return 0;            // 必须是应答
  int ancount = (p[6] << 8) | p[7];
  if (ancount <= 0) return 0;
  uint16_t qd = (p[4] << 8) | p[5];
  int i = 12;
  for (int k = 0; k < qd; k++) {                       // 跳过 question 段
    while (i < n) { int l = p[i]; if (l == 0) { i++; break; } if (l & 0xC0) { i += 2; break; } i += 1 + l; }
    i += 4;
  }
  for (int k = 0; k < ancount && i < n; k++) {
    while (i < n) { int l = p[i]; if (l == 0) { i++; break; } if (l & 0xC0) { i += 2; break; } i += 1 + l; }
    if (i + 10 > n) return 0;
    int type = (p[i] << 8) | p[i+1], rdlen = (p[i+8] << 8) | p[i+9];
    i += 10;
    if (type == 1 && rdlen == 4 && i + 4 <= n)         // A 记录
      return ((uint32_t)p[i] << 24) | ((uint32_t)p[i+1] << 16) | ((uint32_t)p[i+2] << 8) | p[i+3];
    i += rdlen;
  }
  return 0;
}
// 用缓存 IP 构造 A 应答：直接复制 query 头+question，再补一条 A 记录
int buildCachedReply(const uint8_t* q, int qend, uint32_t ip, uint8_t* out, int outCap) {
  if (qend < 12 || qend + 16 > outCap) return 0;
  memcpy(out, q, qend);
  out[2] |= 0x80; out[3] = 0x80;                      // QR=1, NOERROR
  out[6] = 0; out[7] = 1;                             // ANCOUNT=1
  out[8] = out[9] = out[10] = out[11] = 0;
  int k = qend;
  out[k++] = 0xC0; out[k++] = 0x0C;                   // name 指针 → question
  out[k++] = 0x00; out[k++] = 0x01;                   // type A
  out[k++] = 0x00; out[k++] = 0x01;                   // class IN
  out[k++] = 0x00; out[k++] = 0x00; out[k++] = 0x00; out[k++] = 0x3C;  // TTL 60s
  out[k++] = 0x00; out[k++] = 0x04;                   // rdlength 4
  out[k++] = (uint8_t)(ip >> 24); out[k++] = (uint8_t)(ip >> 16);
  out[k++] = (uint8_t)(ip >> 8);  out[k++] = (uint8_t)(ip);
  return k;
}
// DNS 任务主体：独立跑在 core 0（不再占用 loop/core1），避免 Web 服务与 DNS 抢核拖慢转发。
// 借鉴 XDFWeb：同一次查询并发发给前 3 个上级 DNS，谁先回包用谁（消除「超时才切换」的等待）。
void dnsTask(void* /*arg*/) {
  // 配网态 socket 保持绑定 192.168.4.1:53 不动；桥接态由 L2 rxcb 直接拦 DNS，
  // 本任务只休眠，不碰 socket 生命周期（避开历史上 stop/begin 导致 ENOMEM 的坑）。
  bindUpstream();
  for (;;) {
    if (bridgeActive) { delay(50); continue; }
  // 1) 上级响应：事务号高 4 位＝在途槽位，回送前还原客户端原 ID
  //    三路竞速下，同一个 proxyId 发给多个上级：第一个回的匹配成功并清槽，其余因 active=false 被丢弃。
  for (int loop = 0; loop < 12; loop++) {
    int r = dnsOut.parsePacket();
    if (r <= 0) break;
    if (r > 1460) { dnsOut.clear(); continue; }
    static uint8_t a[1500];
    int rn = dnsOut.read(a, r);
    if (rn < 12 || !(a[2] & 0x80)) continue;
    uint16_t rid = dnsId(a, rn);
    int slot = rid >> 12;
    if (slot >= DNS_PEND_MAX || !dnsPend[slot].active || dnsPend[slot].proxy != rid) continue;
    a[0] = dnsPend[slot].id >> 8;
    a[1] = dnsPend[slot].id & 0xFF;
    sendDnsToClient(dnsPend[slot].who, dnsPend[slot].port, a, rn);
    // 回填缓存：把上级答的 A 记录按域名存起来，后续同域名查询本地秒回
    if (dnsPend[slot].host[0]) {
      uint32_t aip = extractAnswerA(a, rn);
      if (aip) dnsCachePut(dnsPend[slot].host, aip);
    }
    dnsPend[slot].active = false;
    // 记住这一路的上级 DNS 真正回了包（dnsOut 就是发往 3 路的那个 socket，remoteIP 即应答源）。
    // 下次查询优先只发它，省掉往不通的公网 DNS 白扔包。
    IPAddress answered = dnsOut.remoteIP();
    if ((uint32_t)answered && answered != dnsFastUp) {
      dnsFastUp = answered; dnsFastMiss = 0;
      logf("[CP] DNS 首选上游锁定 %s（该路实测回包，后续单发降负载）\n", answered.toString().c_str());
    }
    if (!proved) { proved = true; logf("[CP] DNS 转发实测成功\n"); }
  }
  // 2) 超时清理（竞速已大幅降低超时概率，这里只做兜底；不再主动轮换）
  uint32_t now = millis();
  for (int i = 0; i < DNS_PEND_MAX; i++) {
    if (!dnsPend[i].active || now - dnsPend[i].sent <= 1500) continue;
    // 单发锁定的上游若"发包成功但一直无应答"（上级 DNS 静默丢包），sendto 不会报错，
    // 只能靠这里超时发现：连续 3 次超时也清掉锁定，退回三路重新探测。
    if ((uint32_t)dnsFastUp && ++dnsFastMiss >= 3) {
      dnsFastUp = IPAddress(0, 0, 0, 0); dnsFastMiss = 0;
      logf("[CP] DNS 首选上游连续无应答，已退回三路竞速重新探测\n");
    }
    dnsPend[i].active = false;
  }
  // 3) 客户端查询：未放行＝本地劫持；放行后＝白/黑名单过滤 / 转发
  // ★ 每轮只处理 1 个查询——严格对齐官方固件。之前 4 个/轮 × 三路并发 = 单轮 12 个 UDP 包，
  //   delay(1) 下相当于每秒上千包突发，把 lwIP pbuf 池打干（errno=12），NAPT 转发一起饿死。
  //   官方每轮 1 个（3 包/轮），配合客户端播种/缓存，弹窗和上网都不受影响。
  static char host[DNS_HOST_MAX];
  for (int loop = 0; loop < 1; loop++) {
    int len = dnsIn.parsePacket();
    if (len <= 0) break;
    IPAddress who = dnsIn.remoteIP();
    uint16_t  port = dnsIn.remotePort();
    if (len > 1460) { dnsIn.clear(); continue; }
    static uint8_t q[1500], resp[512], fwd[1500];
    int n = dnsIn.read(q, len);
    if (n < 12) continue;
    int qend = dnsQuestionC(q, n, host, sizeof(host));
    if (qend <= 0) continue;
    uint16_t qtype = dnsQType(q, qend);
    uint8_t act = dnsActionC(host, unlocked && cloudAuthorized, allowSnap, blockSnap);
    if (act == DNS_FORWARD && qtype == 28) act = DNS_LOCAL;   // NAPT 只转 IPv4，逼客户端用 A
    // ★ 客户端播种（借鉴 XDFWeb）：新设备接入后，前 N 条查询（或 M 秒内）强制答成门户 IP，
    //   保证各厂商「猜不到的探针域名」也一定看到门户 → 系统必然弹窗。设备一旦真访问了门户
    //   （seedMarkVisited 由 Web 层置位）就结束播种，转入正常转发，不影响上网。
    bool seeding = false;
    portENTER_CRITICAL(&seedMux);
    {
      SeedClient* sc = seedFind((uint32_t)who);
      if (!sc) sc = seedEnsure((uint32_t)who);
      seeding = seedShouldHijack(sc->seeded, sc->qcount, sc->firstMs, millis(), seedWild);
      // ★ 处于播种窗口 + 普通转发域名 → 真正改为本地应答（劫持到门户）并计数。
      //   上一轮重写此处误删了 act = DNS_LOCAL，只剩计数，导致播种完全失效、热点不弹窗。
      // ★ 全 C 判定：seedMux 自旋锁内零堆分配（String 版的 String(".")+p 会 malloc → 锁反转卡死）
      if (seeding && act == DNS_FORWARD && !isProbeHostC(host) && !isExtraProbeC(host)) {
        act = DNS_LOCAL;
        sc->qcount++;
      } else {
        seeding = false;   // 探针/已访问/超窗：不额外劫持
      }
    }
    portEXIT_CRITICAL(&seedMux);
    // DNS 逐条日志默认关闭：后台服务（steam/epicgames/...）每秒几十条，同步串口写会阻塞 loop，
    // 拉低整个转发链路。需要排查时串口发 LOG=1 打开。
    if (verboseLog) {
      static char lastHost[DNS_HOST_MAX]; static uint32_t lastLog = 0;
      if (strcmp(host, lastHost) != 0 || millis() - lastLog > 1000) {
        const char* tag = act == DNS_FORWARD ? "转发" : (act == DNS_LOCAL ? (unlocked ? "本地应答" : "劫持到门户") : "拒绝");
        const char* to  = act == DNS_FORWARD ? " -> 上级" : (act == DNS_LOCAL ? (unlocked ? " -> 192.168.4.1(不放行外网)" : " -> 192.168.4.1(未放行)") : " -> NXDOMAIN");
        logf("[CP] DNS %s %s%s\n", tag, host, to);
        strncpy(lastHost, host, sizeof(lastHost) - 1); lastHost[sizeof(lastHost)-1] = 0;
        lastLog = millis();
      }
    }
    if (act == DNS_LOCAL) {
      int rn = buildLocalReply(q, qend, qtype, apIP, resp, (int)sizeof(resp));
      if (rn > 0) sendDnsToClient(who, port, resp, rn);
      continue;
    }
    if (act == DNS_DENY) {
      int rn = buildNxDomain(q, qend, resp, (int)sizeof(resp));
      if (rn > 0) sendDnsToClient(who, port, resp, rn);
      continue;
    }
    // ★ 放行类 A 查询先查缓存：命中直接本地应答，零转发、零等待（治「反复查同样域名导致卡」）
    if (act == DNS_FORWARD && qtype == 1) {
      uint32_t cachedIp = 0;
      if (dnsCacheGet(host, &cachedIp)) {
        int rn = buildCachedReply(q, qend, cachedIp, resp, (int)sizeof(resp));
        if (rn > 0) sendDnsToClient(who, port, resp, rn);
        continue;
      }
    }
    // ★ 上级发包冷却期：池子刚被打干时暂停转发，本地回 NXDOMAIN 让客户端退避。
    //   只挡「需要转发」的查询，本地劫持/白黑名单/缓存应答全部不受影响。
    if (millis() < dnsSendCoolUntil) {
      int rn = buildNxDomain(q, qend, resp, (int)sizeof(resp));
      if (rn > 0) sendDnsToClient(who, port, resp, rn);
      continue;
    }
    int slot = -1;
    for (int i = 0; i < DNS_PEND_MAX; i++) if (!dnsPend[i].active) { slot = i; break; }
    // 槽满：覆盖「最早发出」的那个（而非静默丢弃新查询——丢弃会让客户端干等超时重传）
    if (slot < 0) {
      uint32_t oldest = 0xFFFFFFFF;
      for (int i = 0; i < DNS_PEND_MAX; i++)
        if (dnsPend[i].sent < oldest) { oldest = dnsPend[i].sent; slot = i; }
    }
    if (slot < 0 || dnsUpCount == 0) continue;
    uint16_t proxyId = (uint16_t)((slot << 12) | (dnsTxSeq++ & 0x0FFF));
    int fn = buildFwdPacket(q, n, proxyId, fwd, (int)sizeof(fwd));
    dnsPend[slot].active = true; dnsPend[slot].who = who; dnsPend[slot].port = port;
    dnsPend[slot].id = dnsId(q, n); dnsPend[slot].proxy = proxyId; dnsPend[slot].sent = millis();
    strncpy(dnsPend[slot].host, host, DNS_HOST_MAX - 1);   // 应答回来时据此回填缓存
    dnsPend[slot].host[DNS_HOST_MAX - 1] = 0;
    if (fn > 0) {
      // ★ 三路并发竞速：同一事务号同时发给前 3 个上级，谁先回包用谁。
      //   消除了旧逻辑「发给单个 → 超时 → 切换 → 再试」的秒级等待（日志里大量"连续超时切换"的根因）。
      // 在临界区内把候选拷到本地，避免 core1 的 initUpstreamDns() 并发改写导致 torn read
      IPAddress race[3]; int raceN = 0;
      portENTER_CRITICAL(&dnsUpMux);
      if ((uint32_t)dnsFastUp && dnsFastMiss < 3) {
        // 已锁定实测可达的上级：单发这一路（1 包），不再往不通的公网 DNS 白扔 2 个包。
        // 连续 3 次发包失败（下方 dnsFastMiss）则清掉锁定，退回三路重新探测。
        race[raceN++] = dnsFastUp;
      } else {
        int nc = dnsUpCount < 3 ? dnsUpCount : 3;
        for (int u = 0; u < nc; u++) race[raceN++] = dnsUp[u];
      }
      portEXIT_CRITICAL(&dnsUpMux);
      int sentOk = 0;
      for (int u = 0; u < raceN; u++) {
        dnsOut.beginPacket(race[u], 53);
        dnsOut.write(fwd, fn);
        if (dnsOut.endPacket()) sentOk++;
      }
      if (sentOk > 0) {
        dnsSendFailStreak = 0;   // 任一路上级发包成功：pbuf 池还健康，取消冷却
        dnsSendCoolUntil = 0;
        dnsFastMiss = 0;         // 锁定的上游发包正常，保持单发
      } else {
        // 三路/单路全失败才释放槽（单路失败无所谓，其他路可能成功回包）
        uint32_t t = millis();
        // 锁定的上游连发 3 次都失败 → 清掉锁定，下次退回三路竞速重新探测可用上游
        if ((uint32_t)dnsFastUp && ++dnsFastMiss >= 3) {
          dnsFastUp = IPAddress(0, 0, 0, 0); dnsFastMiss = 0;
          logf("[CP] DNS 首选上游发包连续失败，已退回三路竞速重新探测\n");
        }
        // ★ 抑制重试风暴：上级全失败时若直接丢包，Windows 会以毫秒间隔疯狂重发同一域名，
        //   把 lwIP pbuf 池打干（errno=12），连 NAPT 转发的 ping 都被拖到 1 秒级/50% 丢包。
        //   本地回一条 NXDOMAIN（无权威记录、不会被长期缓存），客户端几秒后自然重试，链路得以喘息。
        int nx = buildNxDomain(q, qend, resp, (int)sizeof(resp));
        if (nx > 0) sendDnsToClient(who, port, resp, nx);
        dnsPend[slot].active = false;
        // 连续全失败 → 冷却逐级加长（1s → 2s → 上限 5s），让 pbuf 池恢复；任何一次成功立即清零。
        if (++dnsSendFailStreak >= 2)
          dnsSendCoolUntil = millis() + (dnsSendFailStreak > 5 ? 5000UL : (uint32_t)dnsSendFailStreak * 1000UL);
        if (t - lastSendErrLog > 3000)
          logf("[CP] !! DNS 三路上级发包失败 | errno=%d IP=%s 连续=%u 冷却=%u ms\n",
               errno, WiFi.localIP().toString().c_str(), (unsigned)dnsSendFailStreak,
               (unsigned)(dnsSendCoolUntil > t ? dnsSendCoolUntil - t : 0));
        lastSendErrLog = t;
        // ★ 不再重建 socket：反复 stop/begin 是 ENOMEM 的元凶（日志里"转发 socket 已绑"刷屏）。
        //   socket 绑 ANY 一次成功后永久复用；偶发 ENOMEM 会随瞬时压力缓解而自愈，重建只会更糟。
      }
    }
  }
    delay(1);   // 任务内让出 CPU：现在每轮最多 1 个查询 + 3 路回包，严格对齐官方节奏
  }
}

// ===================== 上级 WiFi 状态自愈（非阻塞）=====================
void uplinkLog(const char* tag) {
  int st = (int)WiFi.status();
  logf("[CP] %s | 生效SSID=\"%s\" 密码长度=%u | status=%d(%s) | IP=%s | RSSI=%d\n",
       tag, effSta.c_str(), (unsigned)effPass.length(), st, wifiStatusText(st),
       WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
}
// 指定信道直连上级 AP。
// 关键：AP_STA 单射频下，softAP 钉死在某信道后，STA 若做「盲扫全信道」去关联，
// 常常因为射频被 AP 占用而漏掉目标 → 报 NO_AP_FOUND（即使扫描明明能看到它）。
// 这里先尽量定位目标信道、再 begin(ssid,pass,ch) 直连，绕开盲扫的坑。
// knownCh<=0 时先扫一次拿信道；扫不到就退回盲扫 begin（不指定信道）。
void connectUplink(const String& ssid, const String& pass, int knownCh, const uint8_t* bssid) {
  int ch = knownCh;
  if (ch <= 0 || !bssid) {
    // 扫描一次：既定位信道，也记下信号最强的同名 AP 的 BSSID（防同 SSID 中继选错弱 BSS）
    int n = WiFi.scanNetworks(false, true);
    int best = -1000;
    for (int i = 0; i < n; i++) {
      if (WiFi.SSID(i) != ssid) continue;
      if (ch <= 0) ch = WiFi.channel(i);
      if ((int)WiFi.RSSI(i) > best) {
        best = WiFi.RSSI(i);
        const uint8_t* b = WiFi.BSSID(i);
        if (b) memcpy(upBssid, b, 6);
      }
    }
    WiFi.scanDelete();
  }
  if (ch > 0) attemptSeenCh = ch;   // 记下定位到的信道，瞬时失败自动重试时直连，不再全信道扫描
  WiFi.disconnect(false, false);
  if (ch > 0) {
    // 第 4 参 BSSID：锁定扫描到的那个具体 AP（同 SSID 多 AP 时避免连到信号差的那个）
    bool haveBssid = false;
    for (int i = 0; i < 6; i++) if (bssid && bssid[i]) { haveBssid = true; break; }
    WiFi.begin(ssid.c_str(), pass.c_str(), (int32_t)ch, haveBssid ? bssid : nullptr);
    logf("[CP] 直连上级 AP（信道=%d%s）\n", ch, haveBssid ? " + BSSID锁定" : "");
  }
  else        { WiFi.begin(ssid.c_str(), pass.c_str());                logf("[CP] 直连上级 AP（盲扫信道）\n"); }
}
void forceUplinkRetry() {
  if (!effSta.length()) { logf("[CP] 上级 WiFi 名为空，先在设置里配网\n"); return; }
  // 注意：这是用户显式触发的重连（RETRY 命令 / 网页改了 WiFi），可以打断 AP 信标一次，
  // 属于预期行为。但绝不要在循环里周期性调用它（那才是「热点又没了」的真凶）。
  uplinkRetryAt = 0; consecAuthFail = 0;
  connectUplink(effSta, effPass, lastUpCh, upBssid);   // 带上已知信道 + BSSID 直连，绕开 NO_AP_FOUND，且不再全信道扫描打断射频
  logf("[CP] 立即重连上级 WiFi：SSID=\"%s\" 密码长度=%u\n", effSta.c_str(), (unsigned)effPass.length());
}
// ★ AP 信道跟随上级（纯函数，setup/看门狗/心跳共用）。
// 实测对比（2026-12-05）：跟随上级信道 4 → ping 970ms/50% 丢包；
// 强行改标准信道 11（与 STA 异信道）→ ping 恶化到 2159ms/75% 丢包。
// 结论：单射频 AP_STA 异信道的分时切换代价 >> 同频重叠干扰，必须同信道。
// 想进一步降低干扰只能改【上级路由器】的信道到 1/6/11，板子侧跟随即可。
int pickApChannel(int upCh) {
  return upCh > 0 ? upCh : 6;   // 同信道跟随；扫不到上级才用默认 6
}
// 读取 AP 接口【实际运行】的信道（不是代码里 we think 配置的信道）。
// 单射频 AP_STA 下驱动会在 STA 连接/重连时把 AP 信道拖着走、且不一定发 AP_STOP 事件，
// 所以配置值与真实值可能不一致——这正是"热点莫名断"却抓不到 AP_STOP 的盲区。
// 官方排障文档明确要求用 esp_wifi_get_config(WIFI_IF_AP) 读运行时真实值。
int apRuntimeChannel() {
  wifi_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  if (esp_wifi_get_config(WIFI_IF_AP, &cfg) == 0) return cfg.ap.channel;
  return -1;
}

// AP 存活看门狗：AP 被停且超过阈值仍未自行恢复 → 重新拉起热点（在 core1 心跳里调用）。
// 只重建 AP 接口，不重启整机、不动 STA 连接（避开旧版整机重启看门狗踩过的坑）。
void apWatchdog() {
  if (!apStopSeen) return;                       // 没收到 AP_STOP，或已被 AP_START 清除
  if (millis() - apStopAt < AP_RECOVER_MS) return; // 给正常信道切换留恢复窗口
  apStopSeen = false; apStopAt = 0;              // 单次触发，避免反复 softAP
  int ch = apAutoChannel ? 0 : pickApChannel(lastUpCh);  // auto=IDF 自动跟随，fixed=手动同信道
  // 第5参 max_connection=4，对齐官方 XDF_AP_MAX_CONN：单射频 AP+STA 下，AP 每多挂一个
  // 客户端就多一份 beacon/省电轮询/射频时分开销，默认 10 会显著拉高 ping 抖动并诱发断连。
  bool ok = WiFi.softAP(effAp.c_str(), nullptr, ch, 0, 4);
  if (ok && hasUplink && !bridgeActive) bridgeEnter();
  if (apAutoChannel)
    logf("[CP] AP 看门狗：热点已重新拉起 SSID=%s 信道=自动跟随(0) 结果=%s\n",
         effAp.c_str(), ok ? "成功" : "失败(将再等下一次 AP_STOP)");
  else
    logf("[CP] AP 看门狗：热点已重新拉起 SSID=%s 信道=%d 结果=%s\n",
         effAp.c_str(), pickApChannel(lastUpCh), ok ? "成功" : "失败(将再等下一次 AP_STOP)");
}

void uplinkTick() {
  // ---- AP 存活看门狗（每个 loop 都查，内部自己去抖）----
  apWatchdog();
  // ---- 失败保护期到点：自动恢复一次（只此一次，不是周期锤）----
  // 旧版连续失败后 setAutoReconnect(false) 就再也不连了，上级永久离线；这里做退避自愈。
  if (uplinkRetryAt && millis() >= uplinkRetryAt && effSta.length()) {
    uplinkRetryAt = 0;
    // 不重新打开 setAutoReconnect：那会让驱动层反复全信道扫描挤掉 AP 信标。
    // 每次退避到点只直连一次；失败则由 onStaDisconnected 再次安排退避，绝不永久停连。
    logf("[CP] 失败保护期结束，受控直连重试上级 WiFi（信道=%d + BSSID 锁定，不扫描）\n", lastUpCh);
    connectUplink(effSta, effPass, lastUpCh, upBssid);
    return;   // 让这次连接独立跑，心跳 30s 后再报状态
  }

  // 注意：曾有「连续断线 5 分钟 ESP.restart() 整机看门狗」，已移除（重启解决不了密码问题，
  // 反而定时把热点搞没）。上级重连只由上面的「受控直连退避」负责；AP 掉了由 apWatchdog()
  // 只重建 AP 接口，绝不整机重启。
  if (millis() - lastWifiCheck < 30000) return;   // 30s 一次心跳，绝不做高频动作
  lastWifiCheck = millis();
  bool now = (WiFi.status() == WL_CONNECTED);
  // 桥接态由 onStaGotIp / onStaDisconnected 事件驱动；这里只在「状态衔接异常」时兜底补一次，
  // 绝不主动调 WiFi.begin() 重连（AP_STA 单射频下每次重连扫描都会打断 AP 信标 → 热点又没了）。
  if (now && !hasUplink) {
    hasUplink = true;
    initUpstreamDns(); bridgeEnter();
    logf("[CP] 兜底：检测到已连上但 L2 桥未启用，已补启\n");
  }
  if (now) {
    int r = WiFi.RSSI();
    // 断连诊断：把累计断连/beacon超时/AP停止次数 + 实际客户端数 + DNS冷却状态一次带出。
    // 下次"莫名断掉/卡"直接看这几个数：beaconTimeout 涨=射频被挤/信号弱；AP停止涨=驱动停 AP；
    // 客户端数>2=多余设备抢射频；DNS冷却中=上级发包失败。
    int apCh = apRuntimeChannel();       // AP 真实运行信道（调试关键：不能用配置值代替）
    int staCh = WiFi.channel();
    // 信道漂移检测：单射频 AP_STA 下，STA 重连会把 AP 拖到别的信道，
    // 已关联客户端会被强制踢掉——这就是"热点经常断"，且往往不发 AP_STOP 事件。
    bool drift = (apCh > 0 && staCh > 0 && apCh != staCh);
    logf("[CP] 心跳：上级正常 | 信号=%d dBm | 内存=%u KB | 信道 STA=%d/AP实际=%d | AP客户端=%u(上限4) | "
         "数据面=%s(门户=%s,透传AP=%u/STA=%u,本地=%u) | "
         "断连累计=%u(beacon超时=%u) | AP停止=%u | DNS冷却=%s%s%s\n",
         r, (unsigned)(ESP.getFreeHeap() / 1024), staCh, apCh,
         (unsigned)WiFi.softAPgetStationNum(),
         bridgeActive ? "L2透明桥" : "配网态", apIP.toString().c_str(),
         (unsigned)l2PktAp, (unsigned)l2PktSta, (unsigned)l2PktLocal,
         (unsigned)totalDisconnectCount,
         (unsigned)beaconTimeoutCount, (unsigned)apStopCount,
         (millis() < dnsSendCoolUntil) ? "是" : "否",
         drift ? " | ★信道漂移(AP被拖走,客户端会被踢)" : "",
         r < -75 ? "（信号偏弱，建议挪近路由器）" : "");
  }
  else if (effSta.length()) {
    if (uplinkRetryAt)
      logf("[CP] 心跳：上级 WiFi 未连（失败保护中，约 %u 秒后自动重试）\n",
           (unsigned)((uplinkRetryAt - millis()) / 1000));
    else
      logf("[CP] 心跳：上级 WiFi 未连（受控直连重试待发，禁用驱动层扫描以保护热点）\n");
  }
}

// ===================== 串口命令（网页控制台走这条）=====================
void runCommand(String line) {
  line.trim();
  if (line.startsWith("SET URL=")) {
    String v = line.substring(8); v.trim();
    if (!validUrl(v)) { Serial.println(F("[CFG] ERR 网址不合法")); return; }
    saveConfig(v, effAp, effSta, effPass);
    logf("[CFG] OK 网址已改为 %s\n", effUrl.c_str());
  } else if (line.startsWith("SET STA=")) {
    String v = line.substring(8); v.trim();
    if (!v.length() || !safeField(v, 32)) { Serial.println(F("[CFG] ERR 上级 WiFi 名非法")); return; }
    saveConfig(effUrl, effAp, v, effPass);
    logf("[CFG] OK 上级 WiFi 名=%s\n", effSta.c_str()); forceUplinkRetry();
  } else if (line.startsWith("SET PASS=")) {
    String v = line.substring(9);
    if (!v.length() || !safeField(v, 63)) { Serial.println(F("[CFG] ERR 上级密码非法")); return; }
    saveConfig(effUrl, effAp, effSta, v);
    logf("[CFG] OK 上级密码=%u 位\n", (unsigned)effPass.length()); forceUplinkRetry();
  } else if (line.startsWith("SET CLOUD=")) {
    String v = line.substring(10); v.trim();
    if (v.length() && !validUrl(v)) { Serial.println(F("[CFG] ERR 云控地址需 http(s):// 开头")); return; }
    if (v.length() > CLOUD_URL_MAX) { Serial.println(F("[CFG] ERR 云控地址过长")); return; }
    cloudUrl = v; saveCloudConfig();
    logf("[CFG] OK 云控地址=%s（%s）\n", v.length() ? v.c_str() : "(已禁用)", v.length() ? "下次同步生效" : "清空");
    if (v.length()) cloudSyncNow(true);
  } else if (line == "SYNC") {
    cloudSyncNow(true);
  } else if (line == "OTA" || line.startsWith("OTA=")) {
    String url = line.startsWith("OTA=") ? line.substring(4) : "";
    url.trim();
    if (!url.length()) url = otaUrl;   // 用云端下发的固件地址
    if (!url.length() || !validUrl(url)) { Serial.println(F("[CFG] ERR 没有固件地址：先云控同步或 OTA=<url>")); return; }
    otaStart(url);
  } else if (line == "RETRY") {
    forceUplinkRetry();
  } else if (line == "APCH=auto" || line == "APCH=fixed" || line == "APCH") {
    if (line == "APCH") {
      logf("[CFG] AP 信道策略=%s（当前 AP 实际信道=%d）\n",
           apAutoChannel ? "自动跟随(0)" : "手动固定", apRuntimeChannel());
    } else {
      apAutoChannel = (line == "APCH=auto");
      logf("[CFG] AP 信道策略已切为 %s，下次 AP 重启/看门狗恢复时生效；"
           "当前 AP 实际信道=%d（要立即生效请重启板子）\n",
           apAutoChannel ? "自动跟随(0)" : "手动固定", apRuntimeChannel());
    }
  } else if (line == "SHOW" || line == "WIFI") {
    logf("[CFG] 设备ID=%s | 固件=%s | 硬件=%s rev%d\n",
         deviceId, FW_VERSION, ESP.getChipModel(), (int)ESP.getChipRevision());
    logf("[CFG] URL=%s | AP=%s | STA=%s | 来源=%s\n",
         effUrl.c_str(), effAp.c_str(), effSta.c_str(), usingSaved ? "网页" : "出厂");
    logf("[CFG] 云控=%s | 状态=%s | 白名单=%s | 黑名单=%s | 可升级=%s\n",
         cloudUrl.length() ? cloudUrl.c_str() : "(未启用)",
         cloudOnline ? "已连接" : (cloudUrl.length() ? "离线(用缓存)" : "未启用"),
         cloudAllow.length() ? cloudAllow.c_str() : "(空=不限制)",
         cloudBlock.length() ? cloudBlock.c_str() : "(空)",
         otaVersion.length() ? otaVersion.c_str() : "(无)");
    logf("[CFG] 最近断开：%u - %s | %s\n", lastDisconnectReason, lastDisconnectName,
         wifiReasonHint(lastDisconnectName));
    uplinkLog("[CFG] 上级 WiFi 实时状态");
  } else if (line == "SCAN") {
    Serial.println(F("[SCAN] 扫描 2.4G 附近 WiFi..."));
    int16_t n = WiFi.scanNetworks(false, true);
    if (n < 0) { Serial.printf("[SCAN] 失败 code=%d\n", n); return; }
    Serial.printf("[SCAN] 共 %d 个 AP：\n", n);
    for (int16_t i = 0; i < n; i++)
      Serial.printf("[SCAN] %4d  Ch%2d  %-8s %s\n", (int)WiFi.RSSI(i),
                    (int)WiFi.channel(i), encShort((uint8_t)WiFi.encryptionType(i)),
                    WiFi.SSID(i).c_str());
    WiFi.scanDelete();
  } else if (line == "LOCK") {
    unlocked = false; proved = false;
    for (int i = 0; i < DNS_PEND_MAX; i++) dnsPend[i].active = false;
    logf("[CP] 已锁回门户（停止放行）\n");
  } else if (line == "LOG=1") {
    verboseLog = true;  logf("[CFG] DNS 详细日志=开\n");
  } else if (line == "LOG=0") {
    verboseLog = false; logf("[CFG] DNS 详细日志=关（默认）\n");
  } else if (line == "SEED=1") {
    portENTER_CRITICAL(&seedMux); seedWild = true; seedResetAll(); portEXIT_CRITICAL(&seedMux);
    logf("[CFG] 播种：强制全劫持开（调试用，客户端仍访问不到外网）\n");
  } else if (line == "SEED=0") {
    portENTER_CRITICAL(&seedMux); seedWild = false; seedResetAll(); portEXIT_CRITICAL(&seedMux);
    logf("[CFG] 播种：恢复默认（仅新客户端前 %d 条查询劫持）\n", SEED_MAX_Q);
  } else if (line == "SEED?") {
    int act = 0; char learned[EXTRA_PROBE_CAP] = "";
    portENTER_CRITICAL(&seedMux);
    for (int i = 0; i < SEED_CLIENT_MAX; i++) if (seedClients[i].used) act++;
    strncpy(learned, extraProbeHosts, sizeof(learned) - 1);
    bool wildNow = seedWild;
    portEXIT_CRITICAL(&seedMux);
    logf("[CFG] 播种客户端 %d 台 | 强制全劫持=%s | 学到的探针=%s\n", act,
         wildNow ? "开" : "关", learned[0] ? learned : "(无)");
  } else if (line == "RESET") {
    clearConfig(); logf("[CFG] OK 已恢复出厂默认\n");
  } else if (line == "REBOOT") {
    logf("[CFG] 重启中…\n"); delay(200); ESP.restart();
  } else if (line.length()) {
    Serial.println(F("[CFG] 命令: SET URL= | SET STA= | SET PASS= | SET CLOUD=<url>(空=禁用) |"
                     " SYNC(立即云控同步) | OTA(按云控固件地址升级) | OTA=<url> |"
                     " SHOW | SCAN | RETRY | LOCK | LOG=1|0 | SEED=1|0|? | RESET | REBOOT"));
  }
}
void handleSerial() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (serialLine.length()) { runCommand(serialLine); serialLine = ""; }
    } else if (serialLine.length() < 256) {
      serialLine += c;
    }
  }
}

// ===================== setup / loop =====================
void setup() {
  Serial.begin(115200);
  logBuf[0] = 0; logLen = 0;
  logf("\n[CP] 云控门户 %s 启动\n", FW_VERSION);
  // 设备唯一 ID = 前缀 + efuse MAC（12 位十六进制，出厂恒定）
  {
    uint64_t mac = ESP.getEfuseMac();
    snprintf(deviceId, sizeof(deviceId), "%s%012llX", DEVICE_ID_PREFIX, (unsigned long long)mac);
  }
  loadConfig();
  logf("[CP] 设备唯一 ID=%s | 固件=%s | 硬件=%s rev%d\n",
       deviceId, FW_VERSION, ESP.getChipModel(), (int)ESP.getChipRevision());
  logf("[CP] 生效上级 WiFi：SSID=\"%s\" 密码长度=%u | 来源=%s\n",
       effSta.c_str(), (unsigned)effPass.length(),
       usingSaved ? "NVS(网页/串口保存)" : "固件出厂默认");
  if (!effSta.length())
    logf("[CP] !! 上级 WiFi 名为空：不会调用 WiFi.begin()。去 /config 配网或恢复出厂。\n");

  // AP_STA 双模：热点钉在扫描到的上级信道（见下方 softAP），与 STA 同信道，单射频才不会错位。
  // 注意：不要在 WiFi.mode()（内部已 esp_wifi_start）之后调 esp_wifi_set_country_code——
  // 该 API 必须在 start 之前调用，否则会切换 PHY init data、扰乱 softAP 信道导致热点消失（已踩坑，勿加回）。
  WiFi.mode(WIFI_AP_STA);
  // 15dBm：实测最优档。19.5dBm 时 ping 192.168.4.1（AP 段本机）50% 丢包/1154ms；
  // 降到 15dBm 后 0% 丢包/201ms，且上级 WiFi 照常能连（近端过载缓解，对弱信号上级的
  // 上行影响可忽略）。异信道仍会恶化，保持同信道跟随。
  WiFi.setTxPower(WIFI_POWER_15dBm);
  // ★ 不用驱动层自动重连：AP_STA 单射频下，setAutoReconnect(true) 每次掉线都会全信道扫描，
  //   扫描期间 AP 信标被挤掉 → 运行一段时间后「热点完全搜不到」。
  //   改为 setAutoReconnect(false)，重连全部由 uplinkTick 用 knownCh+BSSID 直连做退避（不扫描）。
  WiFi.setAutoReconnect(false);
  WiFi.setSleep(false);          // 关 STA 省电，防连上后掉线
  // ---- 以下为 ESP32 单射频中继的「降延迟」旋钮（数据流由底层 NAPT 转发，这些直接作用于 WiFi 驱动）----
  // 注：AMPDU 帧聚合的开关在 IDF v5.5 只能在 esp_wifi_init 时通过 wifi_init_config_t 设置，
  //     Arduino 核心内部已固定初始化，固件层无运行时 API 可关（已核实 esp_wifi.h，勿再尝试）。
  // 1) STA 锁定 20MHz 带宽：拥塞信道上比 40MHz 更稳，减少因信道绑定失败导致的重传/延迟尖刺。
  esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20);
  // 2) 明确关闭电源管理（setSleep(false) 之上再加一层保险，避免驱动偷偷进入省电轮询）。
  esp_wifi_set_ps(WIFI_PS_NONE);
  logf("[CP] 已应用 ESP32 中继降延迟旋钮：STA带宽=20MHz | 省电=关\n");
  WiFi.onEvent(onStaDisconnected, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent(onStaGotIp,        ARDUINO_EVENT_WIFI_STA_GOT_IP);
  WiFi.onEvent(onApStart,         ARDUINO_EVENT_WIFI_AP_START);   // AP 因信道变化重启后补开 NAPT
  WiFi.onEvent(onApStop,          ARDUINO_EVENT_WIFI_AP_STOP);    // AP 被停 → 看门狗兜底重新拉起
  WiFi.onEvent(onApStaConnected,  ARDUINO_EVENT_WIFI_AP_STACONNECTED);
  WiFi.onEvent(onApStaDisconnected, ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);

  int upCh = 0;
  if (effSta.length() > 0) {
    logf("[CP] 启动扫描：找上级 AP 信道...\n");
    int n = WiFi.scanNetworks(false, true);
    if (n <= 0) { delay(500); n = WiFi.scanNetworks(false, true); }
    int bestRssi = -1000; uint8_t bestEnc = 255;
    for (int i = 0; i < n; i++) {
      if (WiFi.SSID(i) != effSta) continue;
      if (upCh == 0) upCh = WiFi.channel(i);
      if ((int)WiFi.RSSI(i) > bestRssi) {
        bestRssi = WiFi.RSSI(i);
        bestEnc = WiFi.encryptionType(i);
        const uint8_t* b = WiFi.BSSID(i);
        if (b) memcpy(upBssid, b, 6);
      }
    }
    WiFi.scanDelete();
    if (bestEnc != 255)
      logf("[CP] 上级 AP 加密=%s | RSSI=%d dBm%s\n", encShort(bestEnc), bestRssi,
           (bestEnc==WIFI_AUTH_WPA3_PSK || bestEnc==WIFI_AUTH_WPA2_WPA3_PSK)
             ? "（WPA3/混合：若 4WAY_HANDSHAKE_TIMEOUT，请把路由器改成 WPA2-PSK AES）" : "");
  }
  logf("[CP] 上级 AP \"%s\" 信道=%d%s\n", effSta.c_str(), upCh,
       upCh ? "" : "（未扫到，按默认信道起 AP，STA 持续重试）");

  WiFi.softAPConfig(apIP, apIP, netMask, IPAddress(0, 0, 0, 0), apIP);
  // ★ 热点跟随上级信道（单射频 AP_STA 必须同信道；异信道实测 ping 从 970ms 恶化到 2159ms）。
  //   曾试过 channel=0 让 IDF 自动跟随，但配合国家码调用会扰乱 softAP 信道配置导致热点消失，已回退。
  // ★ channel=0（auto）：让 IDF 统一决定 AP 信道并自动跟随 STA。手动钉死信道时，
  //   STA 每次重连驱动都会停 AP→切信道→起 AP，已连客户端被强制踢掉（"热点经常断"根因）。
  //   fixed 模式保留为回滚开关（串口 APCH=fixed）。国家码调用已移除，不会再触发历史翻车。
  int apCh = apAutoChannel ? 0 : pickApChannel(upCh);
  // max_connection=4（对齐官方）：单射频下限制 AP 客户端数，减少 beacon/时分抢占。
  WiFi.softAP(effAp.c_str(), nullptr, apCh, 0, 4);
  if (apAutoChannel)
    logf("[CP] 热点已启动 SSID=\"%s\" 信道=自动跟随(0)（上级信道=%d）| AP IP=%s\n",
         effAp.c_str(), upCh, WiFi.softAPIP().toString().c_str());
  else
    logf("[CP] 热点已启动 SSID=\"%s\" 信道=%d（上级信道=%d）| AP IP=%s\n",
         effAp.c_str(), pickApChannel(upCh), upCh, WiFi.softAPIP().toString().c_str());

  if (effSta.length() > 0) {
    // 非阻塞：发起 STA 连接后立刻继续，连接结果由 onStaGotIp 事件检测到后开 NAPT。
    // 绝不在此 delay 卡 12s——既拖慢 Web 服务上线，又没必要（AP 已先起好，手机此刻就能连）。
    // 直连到扫描到的信道（upCh），绕开「盲扫漏掉目标 → NO_AP_FOUND」的单射频坑。
    connectUplink(effSta, effPass, upCh, upBssid);
    logf("[CP] 已发起上级 WiFi 连接（非阻塞，结果看后续日志）\n");
  }
  hasUplink = false;   // 由 onStaGotIp 事件置 true 并切入 L2 透明桥
  uplinkLog("上级 WiFi 未连上（配网态，热点仍可弹页）");

  initUpstreamDns();
  if (!dnsIn.begin(apIP, DNS_PORT)) logf("[CP] 致命：DNS 53 端口绑定失败\n");
  // 不在此 bindUpstream()：转发 socket 由 dnsTask 在自己核心内 begin，避免跨核重建。
  logf("[CP] DNS 服务就绪（独立任务/core0 + 三路竞速 + 客户端播种）| 上级候选 %d 个 | 首选 %s\n",
       dnsUpCount, dnsUpCount ? dnsUp[0].toString().c_str() : "(无)");
  // DNS 独立任务钉 core 0：从 loop/core1 移走，避免和 WebServer/lwIP 抢核拖慢数据转发。
  // 栈 4096 足够（报文缓冲是 static），优先级 2。
  xTaskCreatePinnedToCore(dnsTask, "dns", 4096, nullptr, 2, nullptr, 0);

  // 各系统连通性探测端点（返回期望答案，CNA 才会自动关闭）
  const char* PROBE_PATHS[] = {
    "/hotspot-detect.html", "/generate_204", "/gen_204",
    "/connecttest.txt", "/ncsi.txt", "/fwlink",
    "/success.txt", "/success.html", "/canonical.html",
    "/library/test/success.html",
    "/redirect", "/redirect.html"   // 微软 CNA 弹窗地址栏用的路径
  };
  for (const char* p : PROBE_PATHS) web.on(p, probeResponse);

  web.on("/", handleRoot);
  web.on("/go", handleGo);
  web.on("/config", HTTP_GET, []() { handleConfig(""); });
  web.on("/save", HTTP_POST, []() {
    String oldSta = effSta, oldPass = effPass;
    String u   = effUrl;              // 跳转网址只由云端下发，保留缓存不接收表单
    String ap  = web.arg("ap");  ap.trim();
    String sta = web.arg("sta"); sta.trim();
    String p   = web.arg("pass");
    if (!sta.length()) sta = effSta;
    if (!p.length())   p = effPass;
    if (!safeField(ap, 32) || !safeField(sta, 32) ||
        !safeField(p, 63) || ap.length() == 0) {
      web.send(400, "text/plain; charset=utf-8", "参数不合法");
      return;
    }
    saveConfig(u, ap, sta, p);
    bool wifiChanged = (sta != oldSta || p != oldPass);
    logf("[CFG] 网页保存 AP=%s\n", effAp.c_str());
    if (wifiChanged) { logf("[CFG] 上级 WiFi 已改，立即重连\n"); forceUplinkRetry(); }
    handleConfig("已保存");
  });
  web.on("/cloudsave", HTTP_POST, []() {
    String v = web.arg("curl"); v.trim();
    if (v.length() && (!validUrl(v) || v.length() > CLOUD_URL_MAX)) {
      web.send(400, "text/plain; charset=utf-8", "云控地址不合法：需 http(s):// 开头且不超过 192 字符。");
      return;
    }
    cloudUrl = v; saveCloudConfig();
    logf("[CFG] 云控地址已保存=%s\n", v.length() ? v.c_str() : "(禁用)");
    if (v.length()) cloudSyncNow(true);
    handleConfig("已保存");
  });
  web.on("/cloudsync", HTTP_POST, []() {
    cloudSyncNow(true);
    handleConfig(cloudOnline ? "同步成功" : "同步失败");
  });
  web.on("/ota", HTTP_POST, []() {
    if (!otaUrl.length()) { handleConfig("无可用固件地址"); return; }
    handleConfig("升级中，请勿断电");
    // 延迟触发：先让 HTTP 响应发出去，再同步升级（升级会长时间占用 CPU）
    delay(200);
    otaStart(otaUrl);
  });
  web.on("/otaskip", HTTP_POST, []() {
    otaSkipVersion = otaVersion;
    otaPromptPending = false;
    saveCloudConfig();
    web.sendHeader("Location", "/", true);
    web.send(302, "text/plain", "");
  });
  web.on("/wifiscan", handleWifiScan);
  web.on("/wifiset", handleWifiSet);
  web.on("/wifisave", HTTP_POST, handleWifiSave);
  web.on("/wifiresult", HTTP_GET, handleWifiResult);   // 配网结果页：连上才算配好
  web.on("/wififorce",  HTTP_GET, handleWifiForce);    // 配网失败仍要保存此配置
  web.on("/logs", handleLogs);
  web.on("/lock", HTTP_POST, []() {
    unlocked = false; proved = false;
    for (int i = 0; i < DNS_PEND_MAX; i++) dnsPend[i].active = false;
    logf("[CP] 已锁回门户（停止放行）\n");
    handleConfig("已锁回门户：DNS 恢复劫持，再次放行请回首页点「跳转指定网页」。");
  });
  web.on("/reset", HTTP_POST, []() {
    clearConfig(); logf("[CFG] 网页恢复出厂默认\n");
    handleConfig("已清除网页配置，回到固件出厂默认值。");
  });
  web.on("/reboot", HTTP_POST, []() {
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "text/html; charset=utf-8",
             pageWrap("重启中", "<div class=\"card\"><p>正在重启，约 3 秒后重新连接 WiFi。</p>"
                      "<p><a href=\"/?t=net\">返回设置</a></p></div>"));
    delay(300); ESP.restart();
  });
  web.onNotFound([]() {
    // 未知路径（含厂商私有探测端点）同样 302 到门户 IP 绝对 URL，与 probeResponse 一致。
    // 放行状态只影响 DNS/NAPT，不影响这里：始终让系统认为「有门户、需登录」，弹窗保持不自动关。
    seedMarkVisited(web.client().remoteIP());
    learnProbeHost(web.hostHeader(), web.uri());
    String loc = String("http://") + apIP.toString() + F("/");
    web.sendHeader("Location", loc, true);
    web.sendHeader("Cache-Control", "no-store");
    web.send(302, "text/plain", "open portal");
  });

  web.begin();
  logf("[CP] 就绪 | AP=%s | 上行=%s | 云控=%s | TARGET=%s | 配置=%s\n",
       effAp.c_str(), hasUplink ? "OK" : "无",
       cloudUrl.length() ? cloudUrl.c_str() : "(未启用)",
       effUrl.c_str(), usingSaved ? "网页" : "出厂");
  logf("[CP] 浏览器打开 http://%s （启动器首页；右上角齿轮=设置/日志/云控/关于本设备）\n",
       apIP.toString().c_str());
  // 有上行 + 配了云控地址：启动后立即拉一次（非阻塞连接建立，拉取在 loop 空闲做）
  if (hasUplink && cloudUrl.length()) cloudSyncNow(false);
}

void loop() {
  uplinkTick();
  web.handleClient();
  handleSerial();
  // 云控同步：刚拿到上行 IP（needSync）或距上次同步超过 5 分钟 → 拉一次。
  // 拉取本身阻塞几十~几百 ms，低频且不在 DNS 热路径，不影响转发。
  if (hasUplink && cloudUrl.length() && (cloudNeedSync || millis() - cloudLastSync >= CLOUD_SYNC_MS)) {
    cloudNeedSync = false;
    cloudSyncNow(false);
  }
  // 强制 OTA：同步完成后延迟触发，避免阻塞本次 HTTP 响应
  if (otaAutoAt && millis() >= otaAutoAt) {
    otaAutoAt = 0;
    if (hasUplink && otaUrl.length()) otaStart(otaUrl);
  }
  // ★ 对齐官方固件：handleClient() 非阻塞，没延时 core1 会疯狂空转，
  //   和 lwIP/NAPT 数据转发抢 CPU → 延迟飙升。让出 2ms，吞吐反而更高。
  delay(2);
}
