# XDFWeb — ESP32 / ESP32-S3 强制门户网关

让一台受限的 Android 学习机连上 ESP32 的热点后，由系统自己弹出"登录网络"页面，
并借这个 WebView 访问任意网页；流量通过 APSTA + NAPT 转发到上游 WiFi。

不做 TLS 解密、不做 HTML 重写，所以 HTTPS 证书全部正常，速度就是 NAT 的速度。

---

## 文档

完整文档在 [`docs/`](docs/README.md)：

| 文档 | 内容 |
|---|---|
| [架构](docs/architecture.md) | 启动流程、任务与并发、DNS/HTTP 子系统、状态机 |
| [API](docs/api.md) | 页面路由、HTTP 接口、鉴权与错误码 |
| [配置](docs/configuration.md) | 编译期常量、NVS 键、默认快捷入口 |
| [构建与烧写](docs/build-and-flash.md) | PlatformIO、串口、Launchpad、发布流程 |
| [排障](docs/troubleshooting.md) | 串口无输出、boot loop、门户/DNS/Launchpad 问题 |
| [开发](docs/development.md) | 代码约定、并发/安全规则、加页面与接口 |
| [变更记录](docs/changelog.md) | 0.8.0 与之后的修复 |

AI 编码助手先读 [AGENTS.md](AGENTS.md)。

---

## 1. 它怎么工作

```
学习机 ──WiFi──> ESP32(AP 192.168.4.1) ──NAPT──> 上游路由器 ──> 互联网
                    │
                    ├─ DNS :53   只劫持探针域名，其余原样转发上游
                    └─ HTTP :80  未命中路径一律 302 到门户
```

四个关键点：

1. **只劫持探针域名**，不是全局劫持。全局劫持会把所有 HTTPS 打死，这里不会。
2. **探针永远 302、绝不 204**。回了 204，Android 判定网络已验证，`CaptivePortalLogin`
   立刻关闭，浏览器入口就没了。
3. **不做内容代理**。外站靠 NAT 直连，B 站、视频、WebSocket 都是原生的。
4. **新客户端先"播种"全劫持**。各厂商探针域名不同，靠白名单猜不全：客户端接入后前
   8 条查询（或 20 秒内）一律指到网关，保证系统一定看到门户；等它第一次真的访问到
   网关，就结束播种、转入正常转发，并把探针域名记进 NVS，下次开机直接命中。

## 2. 代码结构

| 文件 | 职责 |
|---|---|
| `src/main.cpp` | 启动顺序、主循环、BOOT 键恢复出厂 |
| `src/config.h` | 全部常量（超时、容量、长度上限） |
| `src/state.*` | 全局运行时状态、回绕安全的时间判断、重启调度 |
| `src/store.*` | NVS 读写 + 输入校验（SSID/密码/域名/快捷入口） |
| `src/shortcuts.*` | 默认快捷入口表（**想改默认值就改这里**） |
| `src/net_gateway.*` | AP/STA/NAPT、上游掉线重连、客户端上下线 |
| `src/dns_server.*` | 探针劫持、上游转发、播种、统计、异步自检 |
| `src/latency.*` | 网关 ↔ 上游 TCP 延迟测试（后台任务、HTTP 轮询） |
| `src/web_portal.*` | HTTP 路由、鉴权、限流、JSON 接口 |
| `src/web_ui.*` | 静态页面与样式（flash 里） |
| `src/logo.*` | 作者头像字节数组（由 `tools/gen_logo.py` 从 `assets/logo.png` 生成） |
| `docs/launchpad/` | ESP Launchpad 的 `config.toml` 与发布说明 |
| `docs/` | 架构、API、配置、构建、排障、开发文档（入口 `docs/README.md`） |
| `AGENTS.md` | 给 AI 编码助手的仓库约定与易错点 |
| `.github/workflows/` | 自动构建并发布 ESP Launchpad Pages |

## 3. 安全模型

| 风险 | 处理 |
|---|---|
| 上游局域网访问本机 53/80，被当成公共 DNS/HTTP 服务 | 只接受**本热点网段**的客户端，其余 403 / 丢弃 |
| 任意网页 CSRF 触发恢复出厂 | 改状态的接口全部 **POST + CSRF token**（`/api/scan`、`/speed` 也需 token） |
| DNS rebinding 后同源读 token / 改配置 | `/api/*` 额外校验 `Host` 必须是网关 IP |
| 伪造 DNS 应答污染缓存 | 只接受本次查询发往的上游 IP；校验应答 QNAME；随机事务 ID；缓存键用查询名 |
| 恶意 Host 把任意域名学进劫持列表 | 只学习近期确实被本机劫持过的域名 |
| SSID / 快捷入口里塞 `<script>` 造成 XSS | 前端统一 `esc()` / `textContent`，后端不把用户数据拼进 HTML |
| 超大 Host/URI 撑爆日志堆 | HTTP 日志按 64/96 字节截断 |
| 开放解析器被放大攻击 | DNS 不响应非本网段来源；不实现递归放大 |
| 明文下发上游密码 | 只在本热点内传输，属于可接受范围；不要用默认密码长期运行 |

> 默认热点密码 `xdfweb123` 是公开的。连上后到 **设置 → 本机热点** 改掉即可，
> 密码存在 NVS；也可以改 `config.h` 里的 `XDF_AP_PASS` 换出厂默认值。

## 4. 页面

| 路径 | 用途 |
|---|---|
| `/` | **基础**：居中大标题 + 地址栏 + 自定义快捷入口 + 状态；**上游没连上时顶部会出现一条红色提示和「去连接」按钮** |
| `/welcome` | **首次使用引导**：简介 + 两步走，扫描并连接上游 WiFi |
| `/about` | **关于**：这是什么、怎么做的、已知限制、作者信息（点头像旁的"邮件"弹窗复制地址） |
| `/settings` | **设置**：分「基础」（上游 WiFi + 本机热点密码 + 快捷访问）和「高级」（系统 / DNS / 调试 / 恢复出厂）两栏 |
| `/diag` | 设备能力（编解码/DRM）+ 测速 + DNS 自检 + 延迟测试 |

界面：**默认浅色**，右下角圆钮（或设置 → 基础 → 外观）可切深色，选择记在 localStorage；标题前一个**空心圆点**表示连接状态
（绿色 = 已连接，红色 = 断开）；卡片式布局、等宽数字、无明显 logo。
未配置上游时 `/` 直接 302 到 `/welcome`，省一次点击。

### 快捷入口分两类

两张「表」其实是同一张，靠最后一位 `builtin` 区分，都在 `src/shortcuts.cpp`：

```cpp
static const ShortcutDef ENTRIES[] = {
    {"Solution 论坛", "https://solution.sourcex.dpdns.org/", true}, // true  = 内置，首页「常用」，用户改不了
    {"哔哩哔哩", "https://m.bilibili.com/", false},                  // false = 「我的」的出厂默认，可改
};
```

| 类型 | 展示位置 | 能不能改 | 存哪 |
|---|---|---|---|
| `true`（内置） | 首页「常用」 | 只能改源码重新编译 | 直接编进固件 |
| `false`（我的默认） | 首页「我的」 | 用户可在设置里增删改 | 首次启动写入 NVS |

**改「我的」的默认内容**：在 `ENTRIES[]` 里加行，最后一位写 `false`，重新编译。

默认值只在**首次启动**（或恢复出厂后）写进 NVS；之后用户在界面上改的、包括清空，都以 NVS 为准。
想让新默认值重新生效，长按 BOOT 5 秒恢复出厂。
### 默认搜索引擎

地址栏里输入的不是网址时，走必应搜索。换引擎改 `src/web_ui.cpp` 首页脚本里的这一行：

```js
var SEARCH='https://cn.bing.com/search?q=';
```

## 5. 接口

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/state` | 全部状态（JSON）；`heap` 为字节，另有 `heap_kb` / `min_heap_kb` |
| GET / POST | `/api/shortcuts` | 读取 / 保存快捷入口（保存需 token） |
| GET | `/api/token` | 取 CSRF token |
| POST | `/api/scan` | 启动一次异步扫描，立即返回 running（需 token） |
| GET | `/api/scan/result` | 轮询扫描结果：`state` = running / done / failed |
| POST | `/api/upstream` | 保存上游（需 token；缺省 `extra` 时保留已学习域名） |
| POST | `/api/apppass` | 修改本机热点密码（需 token） |
| POST | `/api/factory` | 恢复出厂（需 token） |
| POST | `/api/debug` | 全局劫持 / 40MHz 开关（需 token） |
| POST | `/api/selftest` | 启动异步 DNS 自检（需 token） |
| GET | `/api/selftest/result` | 自检结果，`state`: 0 未开始 / 1 进行中 / 2 成功 / 3 失败 |
| POST | `/api/latency` | 启动网关 ↔ 上游 TCP 延迟测试（需 token） |
| GET | `/api/latency/result` | 延迟结果，`state`: idle / running / done / failed，含 `min_ms/avg_ms/max_ms/jitter_ms` |
| GET | `/api/log/dns` | DNS 查询日志，`[H]` 表示被劫持 |
| GET | `/api/log/http` | 打到网关的 HTTP 请求 |
| GET | `/speed?kb=2048&t=<token>` | 分块流式下载，测速用（需 token） |

## 6. 烧写与首次配置

支持两块开发板，PlatformIO 环境名不同：

| 环境 | 开发板 | Flash | 分区表 |
|---|---|---|---|
| `esp32dev` | 经典 ESP32 Dev Module | 4MB | `default.csv`，app 1.31MB |
| `esp32s3` | ESP32-S3-DevKitC-1-N8 | 8MB | `default_8MB.csv`，app 3.3MB |

> 其他 S3 模组（N16R8、4MB flash 等）需要按实际 flash 修改 `board_build.flash_size`
> 和 `board_build.partitions`，否则 8MB 分区表可能烧不进去。

```bash
# 经典 ESP32
pio run -e esp32dev -t upload

# ESP32-S3
pio run -e esp32s3 -t upload

# 不指定 -e 时会编译两个目标
pio run

pio device monitor -b 115200
```

S3 默认按 UART 口输出日志；如果只接 S3 的 **Native USB** 口，把
[platformio.ini](platformio.ini) 里 `-DARDUINO_USB_CDC_ON_BOOT=1` 的注释取消后重新编译。
两块板的 BOOT 键默认都是 **GPIO0**，可在 [config.h](src/config.h) 的 `XDF_BOOT_PIN` 改。

串口应出现（约）：

```
================== XDF Web ==================
 固件    : 0.8.0   编译 ...
 芯片    : ESP32-S3 rev0  2 核 @240MHz
 flash   : 8192 KB   堆: ...
 上次复位: POWERON（正常上电）
============================================
[   12345] I sys  热点=XDF-Web-XXXX 密码长度=9 门户=http://192.168.4.1/ 堆=...
```

1. 无配置时是**配置模式**（DNS 全劫持）。连上热点后系统弹门户，会自动进**欢迎页**：
   第 1 步说明它是干什么的，第 2 步扫描并连接你的 2.4G WiFi。
2. 点「保存并连接」后**不重启**，原地切上游：连上就显示"已连接"并给出「开始浏览」；
   密码错或超时会在页面上直接报错，可以立刻改。
3. 切换上游时如果网段和热点撞车（都是 192.168.4.x），会重启重新规划 AP 地址；
   启动时发现冲突则直接换 AP 网段。
4. 配错了：长按 BOOT 键 5 秒恢复出厂。

> ESP32 / ESP32-S3 都只支持 2.4GHz。上游是 5GHz-only 时得先开 2.4G 或手机热点。

### ESP Launchpad 网页烧写

仓库已带 ESP Launchpad 发布配置和工作流：

- 配置：[docs/launchpad/config.toml](docs/launchpad/config.toml)
- 说明：[docs/launchpad/README.md](docs/launchpad/README.md)
- 本地生成合并镜像：[tools/build_launchpad.ps1](tools/build_launchpad.ps1)
- 自动发布 Pages：[.github/workflows/launchpad-pages.yml](.github/workflows/launchpad-pages.yml)

本地生成：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_launchpad.ps1
```

发布后分享：

```text
https://espressif.github.io/esp-launchpad/?flashConfigURL=https://sourcexex.github.io/XDFWeb/launchpad/config.toml?v=3
```

首次使用需要在 GitHub **Settings → Pages → Source** 选择 **GitHub Actions**，
然后推送 `main`（或手动运行 `Publish ESP Launchpad` workflow）。
默认 `github-pages` 环境不允许 tag 部署；如果坚持用 tag，先在
**Settings → Environments → github-pages** 添加 `v*` tag 规则。

## 7. 排障

**连上了但没弹窗**
先手动打开 `http://192.168.4.1/`（门户永远能开，和系统弹不弹无关），再看
`http://192.168.4.1/api/log/http`：

| 看到什么 | 说明 |
|---|---|
| 有 `connectivitycheck.gstatic.com/generate_204` 等行 | 链路正常，是 Android 不再弹通知 → 学习机「忘记网络 → 重连」 |
| 有别的域名 | 那就是它的探针域名，会自动学习；也可手动填到"额外探针域名" |
| 完全空 | 设备没连上热点，或 DNS 没打到我们（对照串口 `[DNS]` 行） |

**页面报 `ERR_NAME_NOT_RESOLVED`**
域名解析失败，不是网络不通。用 `/diag` 的「DNS 自检」分流：

| 现象 | 结论 |
|---|---|
| 自检失败 | 上游网络或网关 DNS 有问题，换上游 |
| 自检成功但 `应答=0` 且 `超时` 涨 | 上游不回 DNS 包（顺手拦 53） |
| 自检成功、`应答` 也涨，网页仍失败 | 浏览器缓存，忘记网络重连 |

**延迟怎么测**

`/diag` 底部新增「延迟」面板：

| 测试 | 含义 |
|---|---|
| 浏览器 ↔ 网关 | 连续 10 次 `/api/state` HTTP 往返，显示 min / avg / max / 抖动 |
| 网关 ↔ 上游 | ESP32 连续 5 次 TCP connect，优先上游 DNS 的 53/TCP，失败再试网关 80、223.5.5.5:443 |

也可以从电脑命令行测：

```powershell
ping -n 20 192.168.4.1
curl.exe -o NUL -s -w "connect=%{time_connect}s ttfb=%{time_starttransfer}s`n" https://www.baidu.com/
```

> ICMP 可能被上游或 NAPT 丢弃，ping 不通时以 `/diag` 的 TCP 延迟和 `curl` 为准。

**扫描不到 WiFi**

- 扫描要切信道，热点会短暂中断 3-5 秒，属正常现象
- 前端会轮询约 16 秒；服务端 15 秒无结果会判失败，再点一次「扫描」即可
- 扫描按钮在扫描期间会禁用，避免并发起多轮扫描
- 隐藏网络（没有名字）不会显示，直接手动输入 SSID 即可
**视频卡**
AP 与 STA 共用一个射频，同屏不要挂多台设备跑视频。

## 8. 实测记录

> 以下为经典 ESP32 的实测；ESP32-S3 目前只验证了编译/分区，尚未做真机吞吐与兼容性测试。

**2026-11-21 ｜ XP11G-G（Android 10 / WebView 97）＋ 经典 ESP32，上游 LEI**

| 项 | 实测 |
|---|---|
| 门户弹出 | ✅ 自动（播种 + 自动学习生效） |
| DNS 转发 | ✅ 转发 142 / 应答 142 / 超时 0 |
| 下载吞吐（服务器路径） | **2.7 Mbps ≈ 341 KB/s** |
| B 站视频 | ✅ 可播放（480P 稳，720P 边缘） |

| 设备能力 | 结果 | 影响 |
|---|---|---|
| H.264 AVC | ✅ | B 站常规档可解 |
| HEVC / H.265 | ❌ | 4K、HDR 档放不了 |
| AV1 / VP9 | 标称 ✅ | 软解，高分辨率会卡 |
| Widevine | ❌ | 爱奇艺/腾讯/优酷会员高清放不了 |

**2.7 Mbps 不是转发上限**。`/speed` 走的是「ESP32 自己当服务器」，被预编译库的
`TCP_SND_BUF=5744` 卡住：5744×8/0.017s ≈ 2.7 Mbps，和实测吻合。真实网页/视频走
NAPT 转发，TCP 窗口是端到端的，不受这个限制。

## 9. 已知限制

- 与学习机的兼容性依赖「系统会弹门户」这一前提；ROM 关掉 `CaptivePortalLogin` 就没辙。
- 只支持 2.4GHz。
- ESP32-S3 目前只完成编译/分区验证，NAPT、门户与吞吐需要真机回归。
- `/api/scan` 扫描时会短暂影响热点。
- 没有 TCP DNS 监听：上游返回 TC=1 的大响应只能截断转发，客户端走 TCP 53 会失败。
- 切到一个错误的上游密码后不会自动回退到旧凭据；需要重新进设置修改。
- DRM 内容（会员高清）在设备层面就播不了，改网络无效。
- 没有 OTA、没有客户端数量限制、没有单元测试。

## 10. 0.8.0 做了什么

> 更完整的版本记录（含 0.8.0 之后的修复）见 [docs/changelog.md](docs/changelog.md)。

### 修 bug

- **后台重连成功不收敛**：首次连接超时后，loop 里的重连只把 `staConnected` 置真，
  没有退出配置模式/关闭全局劫持/重新启用 NAPT。现在统一走 `finishUpstream()`。
- **NAPT 失效不重试**：NAPT 可能在 AP/STA 重启后失效；改为幂等 `ensureNapt()`，
  失败后每 15 秒重试；AP 重启后也会重新启用。
- **softAP 启动失败后 IP 变 0.0.0.0**：不再无条件写回 `softAPIP()`，
  拿不到有效地址时保留配置地址。
- **DNS 缓存污染**：应答必须来自本次查询的上游 IP、QNAME 必须匹配；
  事务 ID 随机化；缓存键用查询名而不是应答名；TTL 按记录值夹在 5–300 秒。
- **DNS 并发**：`cfgExtra` 加锁（DNS 读 / HTTP 写）；DNS 日志加锁；
  播种表与自检状态用临界区；自检加序号，旧应答不会覆盖新结果。
- **DNS 自检总失败**：`skipName` 遇到压缩指针时返回了“被指向名字”的结束位置，
  导致 answer 的 TYPE/CLASS 从 question 段读取，A 记录永远解析不到；
  现在返回原报文里指针之后的位置。正常转发不受影响，但自检和缓存会受影响。
- **响应缓冲/解析**：DNS 名缓冲扩到 256 字节、报文缓冲扩到 2048 字节；
  解析失败（长域名/非 IN/QDCOUNT≠1）也原样转发，不再直接丢包。
- **探针域名投毒**：只学习近期真的被本机劫持过的 Host；Host/URI 做归一化与长度限制。
- **HTTP 日志堆耗尽**：Host 截到 64 字节、URI 截到 96 字节。
- **NVS 半写**：上游 ssid/pass/extra 合并成一条 blob 一次写入；写失败不再改内存，
  加载时校验旧值并自动迁移旧键；AP 密码/快捷入口写失败会返回错误。
- **快捷入口**：UTF-8 安全截断（中文名不再被切坏）；超过 8 条/非法 URL 直接报错；
  缺少 `sc` 参数返回 400；名称上限 16→32 字节。
- **欢迎页清空已学习域名**：`/api/upstream` 缺省 `extra` 时保留旧值。
- **热点密码改完立刻踢客户端**：延迟 600ms 再下发 AP 配置，HTTP 响应先发出去。
- **`/api/state` 截断**：改用 String 拼接，不再依赖固定 760 字节缓冲。
- **`/speed` 客户端断连后卡死**：循环检查连接状态并让出 CPU。
- **DNS rebinding**：`/api/*` 校验 Host 必须是网关 IP；`/speed` 也要求 token。

### UI

- 设置页 heap 单位错误（字节显示成 KB）→ 服务端补 `heap_kb` / `min_heap_kb`，显示“208 KB（最低 193 KB）”。
- 扫描超时从 10s 提到 16s，超时不再误报“没扫到信号”；扫描按钮防连点。
- 自检/保存/调试/恢复出厂全部补 `.catch` 与可见错误文案；调试反馈改用独立 `#dbgmsg`。
- 长 SSID/URL 在 320px 下不再横向溢出；快捷入口在窄屏改为名称/链接分行。
- 补 `aria-live` / `role=status|alert|tab|tabpanel` / `aria-pressed`、键盘可操作扫描项、
  模态框焦点管理、`:focus-visible`、`color-scheme`、安全区、减少动画偏好。
- 默认浅色 + 深色切换；深色下原生控件、placeholder、警告色对比度修正。
- `/diag` 新增延迟面板：浏览器 ↔ 网关（10 次 HTTP RTT）与网关 ↔ 上游（5 次 TCP connect），
  后台任务测量，不阻塞页面；显示 min / avg / max / 抖动。
- 删除无人使用的 `/saved` 页。

### 结构

- `util.h` 增加域名归一化、父域匹配、UTF-8 安全截断等纯函数。
- DNS 的 `Pend`/`DnsTargets`/缓存/日志职责更集中；HTTP 层统一 `guard()` 负责网段 + Host 校验。

### 硬件

- 新增 `[env:esp32s3]`：ESP32-S3-DevKitC-1-N8，8MB flash，`default_8MB.csv`（app 3.3MB）；
  与 `esp32dev` 并存，`pio run` 不指定环境时编译两者。
- BOOT 键改为 `XDF_BOOT_PIN`，两块板默认 GPIO0。
- S3 默认 UART 日志；只接 Native USB 时取消 `-DARDUINO_USB_CDC_ON_BOOT=1` 注释。
- 构建实测：S3 Flash 29.5%（986,336 B / 3,342,336 B），RAM 22.1%（72,376 B）。
- 新增 ESP Launchpad 发布：`docs/launchpad/config.toml`、
  `tools/build_launchpad.ps1` 和 `.github/workflows/launchpad-pages.yml`，
  推送 `main` 即自动构建、合并并发布 Pages（tag 需额外环境规则）。

## 11. 性能

### 先分清两条路径

| 路径 | 谁在传 | 瓶颈 | 实测 |
|---|---|---|---|
| 服务器路径（`/speed`） | ESP32 的 TCP 栈 → 设备 | `TCP_SND_BUF=5744` 的发送窗口 | 2.7 Mbps |
| 转发路径（看视频走这条） | 设备 ↔ 上游服务器，ESP32 只转发 | 2.4G 空口：同一射频收一次、发一次 | 待测，同类硬件 10–15 Mbps |

`/diag` 现在有两个按钮：上面那个仍是服务器路径（参考值），下面「下载 4 × 1 MB」
才是真实转发带宽——**那才是决定能不能看 720P 的数字**。

### 这次做了什么

| 优化 | 效果 |
|---|---|
| DNS 应答缓存（24 条 / 120 秒） | 页面里重复域名直接命中，0 ms 返回，不再打上游 |
| 静态页改用 `send_P` | 每次打开页面少一次约 6 KB 的堆分配 |
| CSRF token 改为首次提交时才取 | 每次打开页面少一个 HTTP 往返 |
| HTTP 连接开 `TCP_NODELAY` | 门户小包不再被 Nagle 攒着，首屏更快 |
| 40MHz 开关（`/adv`，实验性） | 只影响"网关 ↔ 设备"这段空口；能不能真跑 40M 取决于设备和对端 |

> HT40 开了如果反而更差、或设备连不上，长按 BOOT 5 秒恢复出厂即可。

### 还能往上走的两条路

1. **换 ESP-IDF 重编 lwIP**：把 `TCP_SND_BUF` / `TCP_WND` 提到 32 KB，服务器路径
   2.7 → 15 Mbps 量级。转发路径基本不受影响（它的窗口是端到端的）。
2. **换硬件**：卡住转发的是"单射频收一次发一次"这个物理事实，ESP32-S3 也一样；
   要稳定 1080P，OpenWrt 小路由比换芯片更实在。

## 12. 串口日志

`pio device monitor -b 115200` 就能看到，格式统一：

```
[   12345] I net  上游已连 ip=192.168.1.197 gw=192.168.1.1 dns=192.168.1.1
   ↑毫秒    ↑级别 ↑tag
```

### 级别

在 `src/config.h` 里改 `XDF_LOG_LEVEL`：**0=关 1=错误 2=警告 3=信息 4=调试**。
默认 3；调到 4 能看到每条 DNS 查询、每个 HTTP 请求，排障时很有用。

### 启动横幅

```
================== XDF Web ==================
 固件    : 0.8.0   编译 Nov 27 2026 21:10:00
 芯片    : ESP32-D0WD-V3 rev3  2 核 @240MHz
 flash   : 4096 KB   堆: 320 KB
 上次复位: PANIC（固件崩溃！）
============================================
```

`上次复位` 是最值得先看的一行：`POWERON` 正常、`PANIC` 是固件崩了、
`BROWNOUT` 是供电不足、`TASK_WDT` 是任务卡死。

### 关键日志速查

| 场景 | 日志 | 看什么 |
|---|---|---|
| 启动 | `[cfg] 上游=LEI 额外域名=0B …` | 配置有没有读出来 |
| 连不上 | `[wifi] 上游断开 reason=15 4WAY_HANDSHAKE_TIMEOUT（密码错？）` | 断连原因码已翻译成文字 |
| 转发 | `[net] NAPT 已启用` / `NAPT 启用失败: 0x…` | 网关是否真的在转发 |
| 门户 | `[dns] 学到探针域名 xxx（已写入 NVS）` | 为什么会自动弹门户 |
| 解析 | `[dns] 自检成功 www.baidu.com -> 110.242.69.21（9 ms）` | 上游 DNS 通不通 |
| 延迟 | `[lat] 延迟测试 完成：192.168.1.1:53 5/5 2.1/3.4/5.6 ms` | min/avg/max |
| 心跳 | `[sys] up=300s heap=214000 min=198000 sta=1 …` | 每 30 秒一条 |

心跳里的 `min` 是历史最低可用堆；它如果一路下行，就是内存泄漏的信号。