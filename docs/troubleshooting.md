# 排障手册

排障先看三个地方，比反复烧写有效：

| 入口 | 看什么 |
|---|---|
| 串口 115200 | 启动横幅、复位原因、`[net]` / `[dns]` / `[wifi]` 日志 |
| `http://192.168.4.1/api/state` | 上游是否连上、堆、DNS 计数、客户端数 |
| `http://192.168.4.1/diag` | DNS 自检、延迟、服务器路径测速 |

## 串口没有任何输出

### 第一步：确认接的是哪个口

ESP32-S3-DevKitC-1 有两个 USB-C：

| 口 | 默认行为 |
|---|---|
| **UART** | ROM 日志 + 固件日志，115200 8N1 |
| **Native USB** | 默认**没有任何** `Serial` 输出 |

当前 S3 构建是 `ARDUINO_USB_CDC_ON_BOOT=0`，`Serial` 等于 `Serial0`（UART0），
所以接 Native USB 看不到日志是正常的。先换到 UART 口，选对应 COM，115200，
按一下 RST/EN。

只有 Native USB 口时，在 `platformio.ini` 的 `[env:esp32s3]` 取消注释
`build_flags = -DARDUINO_USB_CDC_ON_BOOT=1`，重新编译烧写，再从 USB 口看日志。

### 第二步：排除串口被占用

- 关闭 ESP Launchpad / ESP Web Tools / 其他网页的 Web Serial 页面；
- 关闭其他串口工具（Uartis、Arduino 串口监视器、PuTTY）；
- 插拔板子后 COM 号可能变化，重新确认；
- Windows 设备管理器里看有没有 CP210x / CH343 端口，没有就装驱动或换数据线。

### 第三步：判断固件有没有跑

连一下热点：

- **能看到 `XDF-Web-XXXX`**：固件在跑，问题只是串口口/工具/占用。
- **看不到热点**：看下面的启动失败与 boot loop。

如果 UART 口连 ROM 的 `ESP-ROM:esp32s3-...` 都看不到，那是端口、线、供电或
复位问题，不是应用日志问题。可手动进下载模式（按住 BOOT，点 RST，松开 BOOT），
再执行：

```bash
pio run -e esp32s3 -t upload
pio device monitor -b 115200
```

## 启动失败 / boot loop

启动横幅里的「上次复位」是第一线索：

| 值 | 含义 | 方向 |
|---|---|---|
| `POWERON` | 正常上电 | 正常 |
| `SW` | 软件重启 | 保存配置/恢复出厂/冲突改网段后的正常重启 |
| `PANIC` | 固件崩溃 | 抓完整日志用异常解码器看 backtrace |
| `TASK_WDT` / `INT_WDT` | 任务/中断卡死 | 检查最近改动里的死循环、等锁、阻塞 IO |
| `BROWNOUT` | 供电不足 | 换线/换电源/去掉 USB HUB，WiFi 发射瞬间电流大 |

ROM 日志里的 `rst:0x...`：

| 值 | 常见含义 |
|---|---|
| `0x3` | 软件复位 |
| `0x7` | TG0 看门狗系统复位 |
| `0xe` | 掉电/欠压复位 |

### S3 烧完反复重启（QIO 镜像）

典型日志：

```text
mode:QIO
load:0x3fce2820,len:0x10cc
ets_loader.c 78
rst:0x7 (TG0WDT_SYS_RST)
```

原因：合并镜像的 flash mode 与 PlatformIO 实际烧写参数不一致（镜像 QIO、
实际 DIO）。处理：

1. 用当前 `tools/build_launchpad.ps1` 重新生成（S3 已固定 DIO/80MHz/8MB）；
2. 确认 `.github/workflows/launchpad-pages.yml` 里 S3 是 `--flash-mode dio`；
3. 烧写时勾选 Erase flash，或先 `pio run -e esp32s3 -t erase`。

### 其他启动问题

- 换过分区表后旧 NVS/分区残留：`pio run -e <env> -t erase` 再烧。
- 一直停在 `waiting for download`：芯片在下载模式，按 RST 退出。
- `invalid header` / `checksum error`：镜像与芯片不匹配（ESP32 镜像烧到 S3，
  或反过来），确认 Launchpad 里选的板子类型。

## 热点与门户

### 热点不存在

串口应出现：

```text
[net] 热点已启动 ssid=XDF-Web-XXXX ip=192.168.4.1
```

没有这行说明卡在更早的启动阶段，按上一节处理。热点存在但连不上：

- 密码被改过：忘记网络重连，或长按 BOOT 5 秒恢复出厂；
- 已满 4 个客户端（`XDF_AP_MAX_CONN`）；
- 设备只支持 5GHz（ESP32 只发 2.4GHz）。

### 连上了但不弹门户

先手动打开 <http://192.168.4.1/>——门户永远能开，和系统弹不弹无关。
然后看 <http://192.168.4.1/api/log/http>：

| 日志 | 说明 |
|---|---|
| 有 `connectivitycheck.gstatic.com/generate_204` 等探针行 | 链路正常，是设备不再弹通知 → 学习机「忘记网络 → 重连」 |
| 有陌生域名 | 那可能就是它的探针域名，会被自动学习；也可在设置里手动加「额外探针域名」 |
| 完全空 | 设备没连上热点，或 DNS 没打到网关（对照串口 `[dns]` 日志） |

设计上探针请求**永远 302、绝不 204**：204 会让 Android 认为网络已验证并关闭
`CaptivePortalLogin`，入口就没了。不要为了“消掉感叹号”去改成 204。

### 每次都进欢迎页

说明处于配置模式（NVS 里没有合法上游配置）。完成一次上游保存即可；
如果保存后仍进欢迎页，看串口是否反复 `上游网段与热点同网段`（会重启改网段）。

## 连不上上游

串口会打印断连原因：

```text
[wifi] 上游断开 reason=15 4WAY_HANDSHAKE_TIMEOUT（密码错？）
```

常见 reason：

| reason | 含义 | 处理 |
|---|---|---|
| 15 | 四次握手超时，通常密码错 | 重新输入密码 |
| 201 | 没扫到 AP / SSID 不对 | 确认 2.4GHz、SSID 大小写、隐藏网络手动输入 |
| 200 | 信标丢失 | 距离/干扰，靠近路由器 |
| 205 | 连接失败 | 重试；检查路由器是否开了 MAC 过滤 |
| 2/3/202 | 认证失败/过期 | 企业级认证不支持，换普通 WPA2 网络 |

其他检查：

- 上游必须是 **2.4GHz**，5GHz-only 网络连不上；
- 保存后**不重启**，密码错会直接显示在页面上；
- 首次连接超过 8 秒会先开热点、后台继续重试；重连成功后会自动退出配置模式；
- 上游与热点同网段时会改 AP 网段（启动阶段直接换；运行中切换上游会重启），
  客户端需要重连新 AP。

## DNS 问题

### 页面报 `ERR_NAME_NOT_RESOLVED`

域名解析失败，不是“网线没插”。用 `/diag` 的「DNS 自检」分流：

| 现象 | 结论 |
|---|---|
| 自检失败 | 上游网络或网关 DNS 有问题，换上游 |
| 自检成功，但 `应答=0` 且 `超时` 一直涨 | 上游不回 DNS 包（可能拦了 UDP 53） |
| 自检成功，`应答` 也涨，网页仍失败 | 浏览器缓存，忘记网络重连 |

`/api/state` 里 `dns.ans` 是上游成功应答数、`dns.tmo` 是超时数。正常情况下
`ans` 应该持续增长、`tmo` 不涨。

### 自检总是失败

1. 确认上游已连（`/api/state` 的 `sta=true`）。
2. 换一个自检域名（默认 `www.baidu.com`），排除单个域名问题。
3. 上游 DNS 被运营商/路由器拦截：在路由器上换 DNS，或确认能解析外网域名。
4. 3 秒内没应答就判失败；弱网下多试一次。
5. 看串口 `[dns] 自检查询 ...` 和 `[dns] 自检成功 ...`，确认查询确实发出去了。

> 历史 bug：`skipName()` 处理压缩指针错误曾导致自检永远失败、缓存永远不命中。
> 现在已修复；如果旧固件仍失败，先升级。

### 域名解析慢/偶尔失败

- 缓存 24 条、TTL 5–300 秒；上游切换时会自动清空；
- 上游 DNS 的首包可能慢，属于上游问题；
- `dns.cac` 增长说明缓存命中，重复域名会 0 ms 返回。

## 延迟怎么测

`/diag` 底部有「延迟」面板：

| 测试 | 含义 |
|---|---|
| 浏览器 ↔ 网关 | 连续 10 次 `/api/state` HTTP 往返，显示 min / avg / max / 抖动 |
| 网关 ↔ 上游 | ESP32 连续 5 次 TCP connect：优先上游 DNS `:53`，再网关 `:80`，最后 `223.5.5.5:443` |

命令行辅助：

```powershell
ping -n 20 192.168.4.1
curl.exe -o NUL -s -w "connect=%{time_connect}s ttfb=%{time_starttransfer}s`n" https://www.baidu.com/
```

> ICMP 可能被上游或 NAPT 丢弃；ping 不通时以 `/diag` 的 TCP 延迟和 `curl` 为准。

`/api/latency/result` 的 `state` 为 `failed` 时，`target` 会写中文原因，
例如「上游未连接」「所有目标不可达」。

## 网速慢

先分清两条路径：

| 路径 | 谁在传 | 瓶颈 | 参考 |
|---|---|---|---|
| 服务器路径（`/speed`） | ESP32 的 TCP 栈 → 设备 | `TCP_SND_BUF=5744` | 约 2.7 Mbps |
| 转发路径（看视频走这条） | 设备 ↔ 上游，ESP32 只转发 | 2.4G 同一射频收发 | 依环境而定 |

`/speed` 的数字低不代表转发慢；`/diag` 的「下载 4 × 1 MB」才接近真实转发带宽。

可能原因：

- AP 与 STA 共用一个射频，同屏多设备跑视频会互相拖慢；
- 2.4GHz 干扰、信道拥挤（邻居多、蓝牙/微波炉）；
- 距离/墙体导致速率降档；
- 上游本身带宽不足；
- 40MHz（HT40）实验开关可能反而更差，长按 BOOT 恢复出厂可关掉。

## ESP Launchpad 问题

### `Image file not found`

1. 浏览器直接打开固件地址，确认能下载：
   `https://sourcexex.github.io/XDFWeb/launchpad/xdfweb-esp32.bin?v=3`
2. 用带 `?v=3` 的新链接或无痕窗口，避免旧 404 被缓存；
3. **代理/VPN 可能重置大文件下载**——关闭代理后重试（已实际验证）；
4. 仍不行就用 Launchpad 的 **DIY** 页签，把本地合并镜像直接选进去烧。

### 部署失败：tag 不允许部署

```text
Tag "v0.8.0" is not allowed to deploy to github-pages due to environment protection rules.
```

默认 `github-pages` 环境只允许默认分支。处理：用 `main` 触发，
或在 **Settings → Environments → github-pages → Deployment branch and tag rules**
添加 `v*` tag 规则。

### 烧完不能启动

- 确认镜像与芯片匹配（ESP32 / ESP32-S3 不要选错）；
- 勾选 **Erase flash**；
- S3 必须是 DIO 合并镜像（见 [build-and-flash.md](build-and-flash.md#烧写偏移与参数)）；
- 烧完仍无串口输出：S3 换 UART 口看，Native USB 默认无日志。

## 恢复出厂

- 硬件：长按 BOOT 键 5 秒（默认 GPIO0），松手后自动重启；
- 网页：`POST /api/factory`（需 token），0.8 秒后重启；
- 效果：清空 NVS（上游、热点密码、快捷入口、学习域名、实验开关），
  热点密码回到 `xdfweb123`。

## 串口日志速查

| 场景 | 日志 | 看什么 |
|---|---|---|
| 启动 | `[cfg] 上游=LEI 额外域名=0B ...` | 配置有没有读出来 |
| 启动 | `[net] 热点已启动 ssid=... ip=...` | AP 是否正常 |
| 连不上 | `[wifi] 上游断开 reason=15 ...` | 原因码已翻译 |
| 转发 | `[net] NAPT 已启用` / `NAPT 启用失败` | 网关是否在转发 |
| 门户 | `[dns] 学到探针域名 xxx` | 为什么会自动弹门户 |
| 解析 | `[dns] 自检成功 www.baidu.com -> ...` | 上游 DNS 通不通 |
| 延迟 | `[lat] 延迟测试 完成：...` | min/avg/max |
| 心跳 | `[sys] up=300s heap=... sta=1 ...` | 每 30 秒一条 |

心跳里的 `min` 是历史最低空闲堆；如果一路下行，可能是内存泄漏。

排障时把 `XDF_LOG_LEVEL` 调到 `4`，能看到每条 DNS 查询和 HTTP 请求；
复现后调回 3，避免日志拖慢设备。

## 反馈问题时请附带

1. 固件版本（启动横幅或 `/api/state.ver`）、开发板型号、flash 大小；
2. 「上次复位」那一行和完整启动日志（从 `ESP-ROM` 开始）；
3. 复现步骤、期望结果、实际结果；
4. `/api/state` 输出（**先删掉 SSID/密码等隐私信息**）；
5. 如果是 DNS/门户问题，附 `/api/log/http` 和 `/api/log/dns`。
