# 配置与常量

所有编译期常量在 [src/config.h](../src/config.h)；运行时可改的配置存在 NVS，
通过设置页或 `/api/*` 写入。修改默认值前先读本文，避免改了不生效或超出容量。

## 编译期常量

### 标识与硬件

| 常量 | 默认值 | 说明 |
|---|---|---|
| `XDF_VERSION` | `"0.8.0"` | 固件版本；出现在启动横幅和 `/api/state.ver` |
| `XDF_AP_PREFIX` | `"XDF-Web"` | 热点名前缀，完整 SSID 为 `XDF-Web-XXXX`（MAC 后两字节十六进制） |
| `XDF_AP_PASS` | `"xdfweb123"` | 出厂热点密码；用户在设置里改过后以 NVS `appass` 为准 |
| `XDF_BOOT_PIN` | `0` | BOOT 键 GPIO；可用 `-DXDF_BOOT_PIN=...` 覆盖。长按 5 秒恢复出厂 |
| `XDF_LOG_LEVEL` | `3` | 日志级别：0 关 / 1 错误 / 2 警告 / 3 信息 / 4 调试 |

### 时间

| 常量 | 默认值 | 说明 |
|---|---|---|
| `XDF_STA_WAIT_MS` | `8000` | 启动时等上游连上的时间；超时后先开热点、后台继续重试 |
| `XDF_SEED_MS` | `20000` | 新客户端播种窗口：接入后 20 秒内的查询也劫持 |
| `XDF_REBOOT_DELAY` | `1200` | 修改 HT40 等需要重启时的延迟（毫秒） |

### 容量

| 常量 | 默认值 | 说明 |
|---|---|---|
| `XDF_AP_MAX_CONN` | `4` | softAP 最大客户端数 |
| `XDF_DNS_LOG_MAX` | `40` | DNS 日志环形缓冲条数 |
| `XDF_HTTP_LOG_MAX` | `24` | HTTP 请求日志环形缓冲条数 |
| `XDF_CLIENT_MAX` | `6` | 播种表容量（可同时跟踪的客户端数） |
| `XDF_SEED_MAX_Q` | `8` | 每个客户端播种期最多劫持的非探针查询数 |
| `XDF_PEND_MAX` | `10` | 同时等待上游应答的 DNS 查询数 |
| `XDF_DNS_BUF` | `2048` | DNS 收发报文缓冲（字节） |
| `XDF_SPEED_CHUNK` | `8192` | `/speed` 每块发送字节数 |

### 性能

| 常量 | 默认值 | 说明 |
|---|---|---|
| `XDF_DNS_CACHE_MAX` | `24` | A 记录缓存条数 |
| `XDF_DNS_CACHE_TTL` | `120000` | **预留，当前未使用**；缓存 TTL 实际按上游 TTL 夹在 5–300 秒 |

### 长度与数量上限

| 常量 | 默认值 | 说明 |
|---|---|---|
| `XDF_SSID_MAX` | `32` | 上游 SSID 最大字节数 |
| `XDF_PASS_MAX` | `64` | **预留，当前未使用**；上游密码由 `validStaPass()` 校验 0 / 8–63 / 64 位 hex |
| `XDF_EXTRA_MAX` | `192` | 额外探针域名列表最大字节数（逗号分隔） |
| `XDF_HOST_MAX` | `96` | Host / 域名最大字节数（日志与自检也用它截断） |
| `XDF_DNS_NAME_MAX` | `256` | DNS 名字缓冲（含 NUL），覆盖 RFC 最长 253 字节 |
| `XDF_SC_MAX` | `8` | 自定义快捷入口最大条数 |
| `XDF_SC_NAME_MAX` | `32` | 快捷入口名称最大字节数（UTF-8 安全截断） |
| `XDF_SC_URL_MAX` | `128` | 快捷入口 URL 最大字节数 |
| `XDF_SCAN_MAX` | `40` | 扫描结果同名去重后的最大条目数 |

> 调大这些值会同时增加静态 RAM / flash 占用。改完必须两个环境都编译，
> 并确认 ESP32 的 app 分区（1.31MB）还放得下。

## NVS 键

命名空间：`xdfweb`。实现见 [src/store.cpp](../src/store.cpp)。

| 键 | 类型 | 内容 | 说明 |
|---|---|---|---|
| `up` | string | `ssid\tpass\textra` | **上游配置的唯一权威来源**。三项合并成一个 blob 一次写入，掉电不会新旧混搭 |
| `sc` | string | `名称\tURL\n名称\tURL` | 用户自定义快捷入口；空串表示「我的」为空 |
| `scv` | uchar | `2` | 快捷入口 schema 版本；小于 2 且 `sc` 为空时写入出厂默认，随后置 2 |
| `wild` | bool | 全局劫持偏好 | 配置模式只是临时强制打开，退出后恢复此值 |
| `ht40` | bool | 40MHz 频宽 | 修改后需重启 |
| `appass` | string | 本机热点密码 | 8–63 位可打印 ASCII；启动时校验，非法则回退 `XDF_AP_PASS` |
| `ssid` / `pass` / `extra` | string | 旧版分键格式 | **仅迁移时读取**；成功迁移后写回 `up` |

加载规则：

1. 优先读 `up`，按 `\t` 拆成 ssid / pass / extra；
2. `up` 缺失或校验失败时，尝试旧键 `ssid`/`pass`/`extra`，迁移成 `up`；
3. 仍不合法就按「未配置上游」处理（进入配置模式）；
4. 自动学习到的新探针域名会追加进内存并**更新 `up` blob**，重启后仍生效；
5. 还没配上游（没有 ssid）时学习结果只留在内存，不做持久化。

写入规则：

- 保存上游前先校验：SSID 非空且无控制字符；密码为空（开放网络）、8–63 位
  可打印 ASCII、或 64 位十六进制 PSK；域名规范化后去重、限长。
- 校验失败直接拒绝，不写 NVS，也不改内存。
- 快捷入口有非法行时整体拒绝，不静默丢弃。
- 恢复出厂用 `prefs.clear()`，清空整个 `xdfweb` 命名空间。

## 默认快捷入口

定义在 [src/shortcuts.cpp](../src/shortcuts.cpp)。`builtin = true` 的入口编进固件、
显示在首页「常用」，用户改不了；`builtin = false` 的入口是「我的」的**出厂默认**，
只在首次启动或恢复出厂时写进 NVS，之后以用户修改为准。

当前默认值：

| 名称 | URL | 类型 |
|---|---|---|
| Solution 论坛 | `https://solution.sourcex.dpdns.org/` | 内置 |
| XdFopt 论坛 | `https://xdf.yuelunovo.dpdns.org/` | 内置 |
| XDF虚拟号列表 | `https://sourcexex.github.io/XDFVAScanner/` | 内置 |
| 哔哩哔哩 | `https://m.bilibili.com/` | 我的默认 |
| 必应 | `https://cn.bing.com/` | 我的默认 |
| DeepSeek | `https://www.deepseek.com/` | 我的默认 |

加一行就多一个入口；改完重新编译。想让新默认值对已配置设备生效，
长按 BOOT 5 秒恢复出厂（会同时清掉上游配置）。

## 常见默认值怎么改

| 想改什么 | 改哪里 | 注意 |
|---|---|---|
| 热点名前缀 | `config.h` 的 `XDF_AP_PREFIX` | 后缀由 MAC 决定，无法固定 |
| 出厂热点密码 | `config.h` 的 `XDF_AP_PASS` | 已改过密码的设备以 NVS 为准，需恢复出厂或再改一次 |
| 默认快捷入口 | `shortcuts.cpp` 的 `ENTRIES[]` | `false` 才会进「我的」 |
| 内置探针域名 | `dns_server.cpp` 的 `PROBE_HOSTS[]` | 用户学习到的域名存 NVS，不受影响 |
| 首页默认搜索引擎 | `web_ui.cpp` 中 `var SEARCH=...` | 只影响地址栏非网址输入 |
| 日志详细程度 | `config.h` 的 `XDF_LOG_LEVEL` | 调到 4 会打印每条 DNS/HTTP，排障用 |
| 容量上限 | `config.h` 对应常量 | 同时影响 RAM/flash，两个环境都要编译 |

## 运行时状态

全局单例 `g_rt`（[src/state.h](../src/state.h)）保存运行期状态：上游凭据、
当前 AP IP / SSID / 密码、劫持开关、连接标志、重启调度等。跨任务访问规则：

- `cfgExtra` 必须用 `cfgLock()` / `cfgUnlock()`；
- 其余小字段是 `volatile bool` / 单字，读写足够原子；
- 不要在别的任务里直接改 `String` 字段。

## 日志

格式：

```text
[   12345] I net  上游已连 ip=192.168.1.197 gw=192.168.1.1 dns=192.168.1.1
   ↑毫秒    ↑级别 ↑tag
```

级别：`E` 错误、`W` 警告、`I` 信息、`D` 调试。启动横幅包含版本、芯片、
flash 大小、当前堆和上次复位原因；`PANIC` / `BROWNOUT` / `TASK_WDT` 是最值得
先看的三行。日志速查表见 [troubleshooting.md](troubleshooting.md#串口日志速查)。

## 版本号

发版时同步修改：

1. `src/config.h` 的 `XDF_VERSION`；
2. [changelog.md](changelog.md) 增加一节；
3. [../README.md](../README.md) 的版本相关描述（如有）；
4. [launchpad/config.toml](launchpad/config.toml) 里镜像 URL 的 `?v=` 缓存参数。
