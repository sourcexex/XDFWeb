# 变更记录

只记录对使用者和二次开发有影响的变化。更早的历史看 `git log`。

## 未发布（0.8.0 之后）

- **修复：学习到的探针域名重启后丢失。** 以前只写 NVS 的 `extra` 键，但启动
  加载只认 `up` blob；现在学习结果会更新 `up` blob，下次开机仍命中。
- **修复：ESP32-S3 Launchpad 镜像 boot loop。** 合并镜像从 QIO 改为 DIO，
  与 PlatformIO 实际烧写参数一致；S3 镜像仍补齐到 4MB。
- **修复：Launchpad 报 `Image file not found`。** 镜像 URL 加 `?v=3` 绕过旧缓存，
  S3 镜像从 8MB 降到 4MB，移除会触发 CORS 的 `config_readme_url`。
  另确认：开启代理/VPN 也可能导致大文件下载被重置，关闭后恢复。
- **修复：Pages 部署被环境规则拒绝。** 工作流触发从 tag 改为 `main` +
  `workflow_dispatch`；要用 tag 需在 `github-pages` 环境添加 `v*` 规则。
- **文档：** 新增 `docs/` 系列文档与根目录 `AGENTS.md`。

## 0.8.0

### 网络与稳定性

- 后台重连成功后统一走 `finishUpstream()`：退出配置模式、恢复用户劫持偏好、
  重新启用 NAPT；修复「首次超时、后来连上但一直劫持所有域名」。
- NAPT 改为幂等 `ensureNapt()`，失败每 15 秒重试；AP 重下发后也会重新启用。
- softAP 启动失败不再把 `0.0.0.0` 写回 AP IP，避免 DNS/HTTP 突然全拒。
- 上游断线重连加退避（5/10/20/30 秒），每 3 次改用 `begin()` 重新发起。
- 上游网段与热点冲突：启动时和运行中每 10 秒检查，冲突则重启改 AP 网段。
- WiFi 扫描改异步，不再阻塞 Web 服务；扫描后上游掉线会自动重连。
- 改热点密码延迟 600ms 重下发，HTTP 响应能先发出去。

### DNS

- **修复自检永远失败**：`skipName()` 遇到压缩指针时返回位置错误，导致 answer 的
  TYPE/CLASS 从 question 段读取，A 记录解析不到；现在返回指针之后的位置。
- 缓存防污染：应答必须来自本次查询发往的上游 IP、QNAME 必须匹配；事务 ID 随机；
  缓存键用查询名；TTL 按记录值夹在 5–300 秒。
- 并发保护：`cfgExtra` 加锁、DNS 日志加锁、播种表/自检状态用临界区；
  自检加序号，旧应答不覆盖新结果。
- 缓冲区扩大：名字 256 字节、报文 2048 字节；解析失败（长域名、非 IN、
  QDCOUNT≠1）原样转发，不再丢包。
- 探针域名只学习「近 60 秒确实被本机劫持过」的 Host，防止恶意 Host 投毒。
- 自检改为由 `dnsTask` 发查询，避免 HTTP 线程裸调 lwIP raw API 触发断言。

### HTTP 与安全

- 所有 `/api/*` 校验 `Host` 必须是网关 IP（DNS rebinding 防护）。
- 改状态接口全部 POST + CSRF token；`/api/scan`、`/speed` 也要求 token。
- 只服务热点网段，上游局域网无法访问这些接口。
- HTTP 日志 Host 截 64 字节、URI 截 96 字节，避免长请求耗尽堆。
- `/api/state` 改用 String 拼接，`heap_kb` / `min_heap_kb` 直接可用。
- `/speed` 在客户端断开后退出循环，不再卡死主循环。
- 快捷入口：UTF-8 安全截断、最多 8 条、只接受 http(s)、非法行整体报错。
- NVS：上游三项合并成一条 blob 一次写入；写失败不改内存；旧键自动迁移。

### UI

- 修复设置页 heap 单位错误（字节显示成 KB）。
- 扫描超时 10s → 16s，超时不再误报「没扫到」；扫描按钮防连点。
- 自检/保存/调试/恢复出厂补 `.catch` 与可见错误文案。
- 长 SSID/URL 在 320px 下不横向溢出；快捷入口窄屏分行。
- 补 `aria-live`、`role`、`aria-pressed`、键盘可操作、模态框焦点管理、
  `:focus-visible`、安全区、减少动画偏好。
- 默认浅色 + 深色切换；深色下原生控件、placeholder、警告色对比度修正。
- `/diag` 新增延迟面板（浏览器 ↔ 网关 10 次 HTTP RTT、网关 ↔ 上游 5 次 TCP）。
- 删除无人使用的 `/saved` 页。

### 结构与工具

- `util.h` 增加域名归一化、父域匹配、UTF-8 安全截断等纯函数。
- DNS 的 `Pend` / 目标列表 / 缓存 / 日志职责更集中；HTTP 层统一 `guard()`。
- 统一串口日志与启动横幅（版本、芯片、flash、堆、上次复位原因）。
- `tools/gen_logo.py` 从 `assets/logo.png` 生成 `src/logo.cpp`。

### 硬件与发布

- 新增 `[env:esp32s3]`：ESP32-S3-DevKitC-1-N8，8MB flash，`default_8MB.csv`。
- BOOT 键抽成 `XDF_BOOT_PIN`，两块板默认 GPIO0。
- S3 默认 UART 日志；只接 Native USB 时取消 `-DARDUINO_USB_CDC_ON_BOOT=1` 注释。
- 新增 ESP Launchpad 发布：`docs/launchpad/config.toml`、
  `tools/build_launchpad.ps1`、`.github/workflows/launchpad-pages.yml`。
- 0.8.0 构建占用：ESP32 flash 78.7%、RAM 22.5%；S3 flash 29.7%、RAM 22.1%
  （具体字节随改动浮动）。
