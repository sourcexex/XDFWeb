# AGENTS.md

给 AI 编码助手的仓库说明。**动手前先读这一页**；接口/常量细节见
[docs/](docs/README.md)，用户向说明见 [README.md](README.md)。

## 项目是什么

XDFWeb 把 ESP32 / ESP32-S3 变成强制门户网关：设备连上 `XDF-Web-XXXX` 热点后
系统自动弹登录页，流量经 APSTA + NAPT 转发到上游 WiFi。不做 TLS 解密、
不做 HTML 重写。代码以 Arduino-ESP32 3.3.12 + PlatformIO 构建，当前版本 0.8.0。

## 快速命令

本机 `pio` 可能不在 PATH，用绝对路径：

```powershell
$pio = "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe"

& $pio run                      # 编译两个环境（提交前必做）
& $pio run -e esp32s3           # 只编 S3
& $pio run -e esp32dev -t upload
& $pio device monitor -b 115200
```

合并 Launchpad 镜像：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_launchpad.ps1
```

## 仓库地图

| 路径 | 内容 |
|---|---|
| `src/main.cpp` | `setup()` / `loop()`、BOOT 键、30 秒心跳 |
| `src/config.h` | 全部编译期常量；改容量/超时先看这里 |
| `src/state.*` | `g_rt`、`cfgLock()`、`millis()` 回绕安全判断、重启调度 |
| `src/store.*` | NVS（命名空间 `xdfweb`）读写、输入校验、旧键迁移 |
| `src/net_gateway.*` | AP/STA/NAPT、重连退避、网段冲突 |
| `src/dns_server.*` | 探针劫持、客户端播种、上游转发、缓存、自检 |
| `src/latency.*` | 网关 ↔ 上游 TCP 延迟测试任务 |
| `src/web_portal.*` | HTTP 路由、`guard()`、CSRF、JSON 接口 |
| `src/web_ui.cpp` | 全部页面/CSS/JS（编进 flash，用 `send_P` 发送） |
| `src/util.h` | 字符串/域名纯函数；中文处理必须用它 |
| `docs/` | 架构、API、配置、构建、排障、开发、changelog |
| `docs/launchpad/` | Launchpad `config.toml`、发布说明、生成物（bin 忽略） |
| `tools/` | `build_launchpad.ps1`、`gen_logo.py` |
| `.github/workflows/` | 推 `main` 自动构建并发布 Pages |

## 硬约束（违反会直接烧砖/丢配置/挂门户）

### S3 串口默认走 UART，不走 Native USB

`[env:esp32s3]` 当前是 `ARDUINO_USB_CDC_ON_BOOT=0`，`Serial` = `Serial0`（UART0）。
所以：

- 板子上的 **UART** 口才有 ROM/固件日志（115200 8N1）；
- **Native USB** 口默认没有任何输出，这是预期，不是固件没跑；
- 不要为了“让 USB 有日志”随手打开 `-DARDUINO_USB_CDC_ON_BOOT=1` 而不说明后果：
  打开后 `Serial` 变 USB CDC，UART 日志会消失。

### Launchpad 合并镜像必须是 DIO

| 环境 | 偏移 | 参数 |
|---|---|---|
| `esp32dev` | `0x1000/0x8000/0xe000/0x10000` | `dio 40m 4MB pad 4MB` |
| `esp32s3` | `0x0/0x8000/0xe000/0x10000` | `dio 80m 8MB pad 4MB` |

- 用 QIO 会让 S3 烧录后 boot loop（`rst:0x7 TG0WDT_SYS_RST`）；
- 两个镜像都补齐到 4MB，S3 虽是 8MB flash 也一样（bootloader/分区/应用都在前 4MB）；
- `boot_app0.bin` 从 PlatformIO 包目录找，不要硬编码路径；
- 偏移/参数改了必须同时改 `tools/build_launchpad.ps1` 和
  `.github/workflows/launchpad-pages.yml`，并重跑验证。

### `tools/build_launchpad.ps1` 必须保留 UTF-8 BOM

Windows PowerShell 5.1 解析中文注释依赖 BOM；用某些编辑器/工具保存成无 BOM
会报“字符串缺少终止符”。用 Python 恢复：

```python
open("tools/build_launchpad.ps1", "w", encoding="utf-8-sig").write(text)
```

### 门户永远不要返回 204

Android 收到 204 会认为网络已验证并关闭 `CaptivePortalLogin`，入口就没了。
探针请求一律 302 到门户；`/favicon.ico` 例外（204 无害）。

### 不要全局劫持正常域名

只劫持内置探针域名、NVS 学习到的域名、配置模式/播种窗口。全局劫持会让所有
HTTPS 域名指向网关，证书全挂。用户主动开的 `wild` 是另一回事。

### 跨任务共享 `String` 必须加锁

- `g_rt.cfgExtra`：DNS 任务读、HTTP 任务写，必须 `cfgLock()/cfgUnlock()`；
- 播种表/自检状态：`portMUX` 临界区；
- DNS 缓存只由 `dnsTask` 改，外部用 `dns::cacheClear()`；
- 日志用互斥锁；
- NVS 写盘放在锁外。

### 不要在 HTTP 线程调用 lwIP raw API

`dns_gethostbyname()` 等 raw API 必须由 tcpip 线程/持 core lock 调用；
本工程开了 `ESP_LWIP_ASSERT`，裸调会 panic。自检的做法是：HTTP 只置标志，
`dnsTask` 发查询。

### NVS 写入规则

- 上游 ssid/pass/extra 合并成 `up` blob（`ssid\tpass\textra`）一次写入；
  `load()` 只认这个键；学习到新探针域名时也要更新它；
- 写前必须校验，非法值不落盘；
- 写失败要回滚内存，避免“界面有、重启没了”；
- 旧键 `ssid`/`pass`/`extra` 只用于迁移，不要新增对它们的依赖。

### 中文/UTF-8

- 不要用 `String::trim()`（对负 char 调 `isspace()` 是 UB，会吃汉字首字节），
  用 `trimAscii()`；
- 截断名称用 `truncateUtf8()`，不要按字节硬切；
- 域名先 `normalizeHost()`；Host/URI 进日志前截断（64/96 字节）。

### HTTP 安全

- 每个 handler 先 `guard()`；改状态必须 POST + `tokenOk()`；
- 用户数据进 HTML 用 `htmlEsc()`、进 JSON 用 `jsonEsc()`；
- 所有输入先限长再解析（ssid 32、pass 128、extra 1024、sc 4096、host 256）；
- `/api/*` 的 Host 必须是网关 IP（DNS rebinding 防护），不要放宽。

## 改动检查清单

### 改代码

1. `pio run` 两个环境都成功（ESP32 flash 已用约 79%，注意别超 app 分区）；
2. 涉及 DNS 解析时，覆盖压缩指针/普通应答/TC=1/QDCOUNT≠1/超长域名；
3. 涉及内存时看 `/api/state` 的 `min_heap` 是否持续下降；
4. 行为变化同步更新 `docs/` 与 [docs/changelog.md](docs/changelog.md)。

### 改接口/页面

- 更新 [docs/api.md](docs/api.md)（参数、响应、错误码、鉴权）；
- 页面用 `send_P`，别把大段 HTML 放栈上；
- 新页面从导航/设置页可进入，320px 宽不横向溢出。

### 改配置/常量

- 更新 [docs/configuration.md](docs/configuration.md)；
- 容量类改动确认 S3 与 ESP32 都还能编译、RAM 够用。

### 发版

1. 改 `src/config.h` 的 `XDF_VERSION`；
2. 更新 `docs/changelog.md`、README 相关描述；
3. 更新 `docs/launchpad/config.toml` 镜像 URL 的 `?v=`（绕缓存）；
4. `pio run` → `build_launchpad.ps1` → 推送 `main` → 等 Pages 工作流；
5. 真机冒烟：Erase → 烧写 → 热点 → 门户 → DNS 自检 → 延迟 → 视频。

## 常见坑速查

| 现象 | 先查 |
|---|---|
| S3 串口无输出 | 是否接的 UART 口；Launchpad/Chrome 是否占着串口；是否按了 RST |
| 烧完 boot loop | 合并镜像是否 DIO；是否 ESP32 镜像烧到 S3；Erase flash |
| Launchpad `Image file not found` | 代理/VPN、旧缓存（`?v=`）、直链能否下载 |
| Pages 部署被拒 | tag 触发被 `github-pages` 环境规则拒绝；用 `main` |
| 门户不弹 | `/api/log/http` 有无探针请求；是否误返回 204；学习机忘记网络重连 |
| DNS 自检失败 | 上游是否连上；上游是否拦 UDP 53；3 秒超时 |
| `pio` 找不到 | 用 `~/.platformio/penv/Scripts/platformio.exe` |
| 脚本中文解析失败 | 脚本是否 UTF-8 BOM |
| 中文变乱码 | 是否用了 `String::trim()`/按字节截断 |

## 提交约定

- 提交信息：`fix:` / `feat:` / `perf:` / `style:` / `docs:` / `chore:` + 中文摘要；
- 一个提交只做一件事；
- 不提交 `.pio/`、`_site/`、`docs/launchpad/*.bin`；
- 仓库统一 LF（`.gitattributes`），不要让编辑器改成 CRLF。

## 文档地图

- [docs/README.md](docs/README.md) — 文档索引
- [docs/architecture.md](docs/architecture.md) — 架构、并发、状态机
- [docs/api.md](docs/api.md) — HTTP API
- [docs/configuration.md](docs/configuration.md) — 常量、NVS、默认值
- [docs/build-and-flash.md](docs/build-and-flash.md) — 构建、烧写、发布
- [docs/troubleshooting.md](docs/troubleshooting.md) — 排障
- [docs/development.md](docs/development.md) — 开发规范
- [docs/changelog.md](docs/changelog.md) — 变更记录
- [docs/launchpad/README.md](docs/launchpad/README.md) — Launchpad 发布
