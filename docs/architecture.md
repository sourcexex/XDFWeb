# 架构

本文说明 XDFWeb 的运行方式、模块边界与并发约束。接口细节见 [api.md](api.md)，
常量与 NVS 见 [configuration.md](configuration.md)。

## 1. 定位与非目标

**目标**：让一台「连上 WiFi 后由系统自动弹出登录页」的受限设备，获得一个可用的
WebView 入口；WebView 里的流量走 NAT 直连上游，尽量不牺牲速度与兼容性。

**非目标**：

- 不做 TLS 中间人、不重写 HTML —— 否则证书报错、视频/WebSocket 全挂。
- 不做全局 DNS 劫持 —— 只在必要时劫持探针域名，其余原样转发。
- 不做通用路由器：没有 OTA、没有客户端限速、没有防火墙规则。

## 2. 总览

```
学习机 / 手机
   │  WiFi（WPA2，AP 192.168.4.1）
   ▼
┌──────────────────────────── ESP32 / ESP32-S3 ────────────────────────────┐
│  softAP + DHCP                                                            │
│    │                                                                      │
│    ├─ UDP :53   dnsTask（core 0）                                          │
│    │     ├─ 探针域名 / 播种期 / 全局劫持 → 应答 A = AP IP（TTL 60）         │
│    │     └─ 其余 → 转发上游 DNS，校验来源/QNAME，缓存 A 记录               │
│    │                                                                      │
│    ├─ TCP :80   WebServer（loop task，core 1）                             │
│    │     ├─ 页面 / 设置 / 诊断（静态页在 flash，send_P）                   │
│    │     ├─ /api/*（JSON，改状态需 CSRF token）                            │
│    │     └─ 未命中路径 → 302 到门户                                        │
│    │                                                                      │
│    └─ NAPT（esp_netif_napt_enable）→ STA 接口                              │
│                                                                           │
│  latencyTask（core 0）：TCP connect 延迟测试，结果供 /api/latency/result   │
└───────────────────────────────────────────────────────────────────────────┘
   │  STA（2.4GHz）
   ▼
上游路由器 → 互联网
```

## 3. 启动流程

入口在 [src/main.cpp](../src/main.cpp) 的 `setup()`，顺序不能随意调整：

1. `Serial.begin(115200)` + 启动横幅：版本、芯片、flash、堆、上次复位原因。
2. `pinMode(XDF_BOOT_PIN, INPUT_PULLUP)`：BOOT 键长按 5 秒恢复出厂。
3. `store::begin()` / `store::load()`：打开 NVS、校验并迁移配置、填充 `g_rt`。
4. `WiFi.persistent(false)`、关省电、关自动重连（重连由 `gw::loop()` 统一调度）、
   扫描超时 8 秒。
5. `gw::start()`：起 AP；有上游配置就同时连 STA 并启用 NAPT。
6. `dns::start()`：起 `dnsTask`，绑定 `:53` 和上游侧 `:5353`。
7. `lat::start()`：起延迟测试任务。
8. `web::start()`：注册路由、生成 CSRF token、启动 HTTP 服务。
9. 打印「就绪」，进入 `loop()`。

`loop()` 每轮只做五件事：`web::loop()`（处理 HTTP + 扫描状态机）、`gw::loop()`
（重连/NAPT/AP 重下发）、BOOT 键检测、重启调度、30 秒心跳。

## 4. 运行状态机

### 4.1 配置模式（无上游）

条件：`g_rt.cfgSsid` 为空。进入时：

- `WiFi.mode(WIFI_AP)`，只开热点，NAPT 不启用；
- `configMode = true`、`wildMode = true`：所有 DNS 查询都指到网关，
  保证任何厂商的探针都能看到门户；
- `/` 直接 302 到 `/welcome`。

### 4.2 网关模式（有上游）

条件：NVS 中有合法的 SSID/密码。启动时 `WiFi.mode(WIFI_AP_STA)` 并 `WiFi.begin()`，
最多等 `XDF_STA_WAIT_MS`（8 秒）：

- 连上且拿到 IP：检查上游与 AP 是否同网段。启动阶段发现同网段时直接改 AP 地址
  （上游是 `192.168.5.x` 时改 `192.168.4.1`，否则改 `192.168.5.1`）；
  运行中切换上游/重连时发现冲突则重启重新规划。然后开 AP、启用 NAPT、清 DNS 缓存。
- 超时：先只开热点，`staConnected = false`，交给 `gw::loop()` 后台重连。

连上后的收尾统一走 `finishUpstream()`：退出配置模式、把 `wildMode` 恢复成用户偏好
`wildCfg`、幂等启用 NAPT、清缓存。**后台重连成功也走这里**，否则会出现
「第一次超时、后来连上，但所有域名仍被劫持」的问题。

### 4.3 上游重连

`gw::loop()` 在 STA 断开时按退避重连：

| 失败次数 | 间隔 | 动作 |
|---|---|---|
| 1 | 5 s | `WiFi.reconnect()` |
| 2 | 10 s | `WiFi.reconnect()` |
| 3 | 20 s | 第 3 次起改用 `WiFi.disconnect()` + `WiFi.begin()` |
| 4+ | 30 s（封顶） | 每 3 次重新 `begin()`，其余 `reconnect()` |

连接成功后 `failCount` 清零。`beginUpstream()`（页面保存上游）会立即断开旧连接、
清缓存并重新 `begin()`，20 秒内没连上就转后台重试。

### 4.4 会重启的场景

| 场景 | 延迟 | 原因 |
|---|---|---|
| 上游网段与热点网段冲突（启动时或运行中每 10 秒复查） | 1.5 s | 需要重新规划 AP 地址 |
| 修改高级设置里的 HT40 频宽 | `XDF_REBOOT_DELAY`（1.2 s） | 射频参数在启动时应用 |
| 恢复出厂 | 0.8 s | 清 NVS 后重新初始化 |
| 长按 BOOT 5 秒 | 100 ms 后 `ESP.restart()` | 恢复出厂 |

改热点密码**不重启**：HTTP 先应答，600 ms 后重新下发 softAP 配置，已连客户端会掉线重连。

## 5. 任务与并发模型

| 执行体 | 核 / 优先级 | 职责 |
|---|---|---|
| Arduino `loop()` 任务 | core 1 | `web::loop()`（HTTP + 扫描）、`gw::loop()`、心跳、重启调度 |
| `dnsTask` | core 0 / 2 | 收 DNS、劫持/转发/缓存、自检、DNS 日志 |
| `latencyTask` | core 0 / 1 | TCP connect 延迟测试，结果由 HTTP 轮询 |
| lwIP / WiFi 驱动任务 | SDK 内部 | 协议栈、事件回调 |

共享状态与保护方式：

- `g_rt.cfgExtra`（自动学习的探针域名）：**互斥锁** `cfgLock()` / `cfgUnlock()`。
  DNS 任务读、HTTP 任务写；`String` 扩容会换指针，不加锁就是 use-after-free。
  锁只保护字符串，NVS 写盘在锁外做。
- 播种表、自检状态：`portMUX` 临界区（只含小结构，不分配内存）。
- DNS 应答缓存：只由 `dnsTask` 访问；外部通过 `dns::cacheClear()` 置标志，
  由 DNS 任务自己清。
- DNS 日志：`SemaphoreHandle_t` 互斥，因为 `String` 写/读跨任务。
- HTTP 日志、扫描状态：只在 loop 任务里访问。
- NVS：只在 loop 任务里写（DNS 学习时写盘也由 DNS 任务调 `store::addProbeHost`，
  它内部加 `cfgLock` 后复制快照再写盘）。

**硬约束**：不要在 HTTP 线程里直接调用 lwIP raw API（例如 `dns_gethostbyname`）。
工程开了 `CONFIG_LWIP_TCPIP_CORE_LOCKING` 和 `ESP_LWIP_ASSERT`，裸调会断言 panic。
自检因此改为「HTTP 只置标志，`dnsTask` 自己发查询」。

## 6. DNS 子系统

实现：[src/dns_server.cpp](../src/dns_server.cpp)。

### 6.1 监听与上游

- 客户端侧：UDP `:53`（`sock`）。
- 上游侧：UDP `:5353`（`upSock`），只向 `:53` 发查询。
- 上游目标按顺序去重：`WiFi.dnsIP(0)`、`WiFi.dnsIP(1)`、网关 IP、`223.5.5.5`。
  同一查询会发给所有目标，**谁先回用谁**；应答必须来自本次发往的目标地址。

### 6.2 劫持判定

满足其一就劫持：

1. `g_rt.wildMode`：用户开的全局劫持，或配置模式临时强制打开；
2. QNAME 命中探针域名：内置 15 个（Google/小米/vivo/OPPO/华为/荣耀/Apple/
   Microsoft/Firefox/Ubuntu）+ NVS 里学习到的额外域名；
3. 客户端仍在「播种期」（见 6.3）。

劫持应答：A 查询返回 `A = AP IP`、TTL 60；其它 QTYPE 返回空答案（NOERROR），
让客户端快速回落 IPv4。域名匹配支持父域：`a.example.com` 命中 `example.com`。

**永远不返回 204。** Android 收到 204 会认为网络已验证，直接关闭
`CaptivePortalLogin`，浏览器入口就没了。探针请求一律 302 到门户。

### 6.3 客户端播种

各厂商探针域名不同，白名单不可能全覆盖。新客户端第一次发 DNS 时登记：

- 前 `XDF_SEED_MAX_Q`（8）条**非探针**查询，或接入后 `XDF_SEED_MS`（20 秒）内，
  所有查询都指到网关；
- 客户端访问到 `/` 或未注册路径（探针请求会走 404 分支）时，`dns::noteHttp()`
  标记 `seeded = true`，播种结束；
- 若访问路径像探针（`generate_204` / `gen_204` / `hotspot-detect` /
  `connecttest` / `ncsi` / `success.txt`），且该 Host 近 60 秒内确实被本机劫持过，
  就写入 NVS 的探针域名列表，下次开机直接命中；
- 客户端全部离开热点时 `dns::clientsReset()` 清空播种表，重连后重新弹门户。

### 6.4 转发与校验

- 只处理单问题、CLASS IN 的查询；解析失败（长域名、QDCOUNT≠1 等）**原样转发**，
  不劫持也不缓存，不再直接丢包。
- 每个待答查询占一个 `Pend`（10 个），事务 ID 高位置 1、低 4 位放下标、
  其余位随机，避免与客户端/上游的 ID 冲突。
- 应答校验：来源 IP 必须在本次目标列表里；QNAME 必须与查询一致；
  TC=1 的应答不用于缓存；2 秒未回算超时。
- 回给客户端前把事务 ID 改回客户端原值。

### 6.5 应答缓存

- 24 条，只缓存 A 记录，键是**查询名**（不是应答里的名字）。
- TTL 取上游值并夹在 5–300 秒；缓存只在 `dnsTask` 内读写。
- 上游切换/断开、恢复出厂等场景调用 `dns::cacheClear()`。

### 6.6 DNS 自检

`/api/selftest` 只设置请求标志和序号；`dnsTask` 构造一条 A 查询
（TID `0x7F7F`）发往上游目标，3 秒无应答判失败。序号保证「连点两次」时
旧应答不会覆盖新结果。结果由 `/api/selftest/result` 轮询。

> 历史坑：`skipName()` 遇到压缩指针时曾返回「被指向名字」的结束位置，
> 导致 answer 的 TYPE/CLASS 从 question 段读取，A 记录永远解析不到，自检总失败。
> 现在返回原报文里指针之后的位置。

### 6.7 日志

DNS 日志是 40 条环形缓冲，`[H]` 表示被劫持。重复查询只刷新时间不重复占位，
长域名截到 96 字节；通过 `/api/log/dns` 查看。

## 7. HTTP 子系统

实现：[src/web_portal.cpp](../src/web_portal.cpp)，静态页在 [src/web_ui.cpp](../src/web_ui.cpp)。

每个请求先过统一 `guard()`：

1. 来源 IP 必须在热点网段（`inApSubnet`），否则 403；
2. `TCP_NODELAY`，并加 `X-Content-Type-Options` / `Referrer-Policy` /
   `X-Frame-Options` 安全头；
3. `/api/*` 额外校验 `Host` 必须等于网关 IP（去掉端口和末尾点），
   防 DNS rebinding。

改状态的操作全部是 POST 且要求 `t` 参数等于启动时生成的 32 位随机 token
（`/api/token` 获取，8 位十六进制）。`/speed` 也要求 token。

未注册路径：先记 HTTP 日志、`dns::noteHttp()` 结束播种，然后 302 到门户；
`/favicon.ico` 返回 204。

## 8. NVS 布局

命名空间 `xdfweb`。上游凭据合并成一条 blob 原子写入，避免掉电后
SSID/密码/域名新旧混搭。键名与迁移规则见 [configuration.md](configuration.md#nvs-键)。

## 9. 容量与常量

全部集中在 [src/config.h](../src/config.h)，文档表格见
[configuration.md](configuration.md#编译期常量)。关键容量：

| 项 | 值 |
|---|---|
| AP 最大客户端 | 4 |
| DNS 日志 / HTTP 日志 | 40 / 24 条 |
| 播种客户端 / 查询数 / 窗口 | 6 / 8 条 / 20 秒 |
| 待答 DNS 查询 | 10 |
| DNS 报文缓冲 / 名字缓冲 | 2048 / 256 字节 |
| 应答缓存 | 24 条，TTL 5–300 秒 |
| 快捷入口 | 8 条，名称 32 字节、URL 128 字节 |
| 扫描结果 | 同名去重后最多 40 个 |

## 10. 为什么这样设计

- **只劫持探针域名**：全局劫持会让所有 HTTPS 域名指向网关，证书全部失败；
  门户只需要系统探针那几条。
- **探针永远 302**：204 会让 Android 关闭门户入口；302 才会让系统保留登录页。
- **不做内容代理**：外站由 NAPT 直连，B 站、视频、WebSocket 都是原生流量。
- **播种 + 学习**：不依赖一份固定白名单，也不误伤正常域名；学到后写 NVS 加速下次。
- **就地上游切换**：保存配置不重启，密码错能在页面上立刻看到，不用等重启。
- **NAPT 幂等重试**：NAPT 会随网卡重启失效，做成幂等函数并由 loop 每 15 秒补一次。

## 11. 已知限制

- 只支持 2.4GHz；AP 与 STA 共用一个射频，多设备同时看视频会互相拖慢。
- 没有 TCP DNS 监听：上游返回 TC=1 的大响应只能截断转发，客户端走 TCP 53 会失败。
- 上游密码改错后不会自动回退旧凭据，需要重新进设置。
- 没有 OTA、没有客户端限速/隔离、没有单元测试。
- ESP32-S3 已验证编译、烧写和端口映射；吞吐与长期稳定性仍需真机回归。
- DRM 内容（会员高清）在设备层面就播不了，改网络无效。
