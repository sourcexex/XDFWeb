# HTTP API 与页面路由

服务在 `http://<网关 IP>/`（默认 `192.168.4.1`）监听 80 端口。实现见
[src/web_portal.cpp](../src/web_portal.cpp)，页面内容见 [src/web_ui.cpp](../src/web_ui.cpp)。

## 通用约定

**只服务热点网段。** 来源 IP 不在 AP 网段（默认 `192.168.4.0/24`）一律 403，
上游局域网无法把这里当公共 API。

**API 必须用网关 IP 访问。** `/api/*` 会校验 `Host` 头等于网关 IP（忽略端口和
末尾的点），否则返回 403 `{"ok":0,"err":"host"}`。这是 DNS rebinding 防护：
恶意域名先解析到公网、再 rebinding 到网关时，同源请求会因 Host 不匹配被拒。

**改状态要 CSRF token。** 所有 POST 接口和 `/speed` 都要求 `t` 参数，值为
`GET /api/token` 返回的 8 位十六进制数。token 在每次启动时用 `esp_random()`
重新生成，重启后旧 token 失效。

**没有 CORS 头。** 接口只供同源页面使用；不要尝试从其他站点跨域调用。

**安全响应头**：所有通过 `guard()` 的响应都带
`X-Content-Type-Options: nosniff`、`Referrer-Policy: no-referrer`、
`X-Frame-Options: SAMEORIGIN`。

**参数位置**：GET 用 query string；POST 用 `application/x-www-form-urlencoded`
（query string 也接受，但推荐 body）。

**错误格式**：

```json
{"ok":0,"err":"token"}
```

`err` 是稳定的英文标识或中文提示；HTTP 状态码见文末[错误码](#错误码)。

## 页面路由

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/` | 门户首页。未配置上游（配置模式）时 302 到 `/welcome` |
| GET | `/welcome` | 首次使用向导：扫描并连接上游 WiFi |
| GET | `/settings` | 设置页；`/adv` 是旧链接，仍指向同一页 |
| GET | `/diag` | 设备能力、测速、DNS 自检、延迟测试 |
| GET | `/about` | 关于页、作者信息 |
| GET | `/style.css` | 全站样式（缓存 5 分钟） |
| GET | `/theme.js` | 主题初始化脚本（缓存 5 分钟） |
| GET | `/logo.png` | 作者头像，PNG 字节在 flash（缓存 1 天） |
| GET | `/speed` | 测速下载流，见下文（需 token） |
| 其他 | 任意路径 | 记日志、结束播种、302 到门户；`/favicon.ico` 返回 204 |

页面本身没有登录态，能连上热点就能打开；修改类操作才要求 token。

## 认证流程

```bash
# 1. 取 token
curl -s http://192.168.4.1/api/token
# {"t":"9e3779b9"}

# 2. 带 token 调用
curl -s -X POST "http://192.168.4.1/api/debug?t=9e3779b9" -d "wild=1"
```

PowerShell 示例：

```powershell
$t = (curl.exe -s http://192.168.4.1/api/token | ConvertFrom-Json).t
curl.exe -s -X POST "http://192.168.4.1/api/upstream?t=$t" `
  --data-urlencode "ssid=MyWiFi" `
  --data-urlencode "pass=secret123"
```

## 接口一览

| 方法 | 路径 | 鉴权 | 作用 |
|---|---|---|---|
| GET | `/api/state` | 无 | 完整状态 JSON |
| GET | `/api/token` | 无 | 取 CSRF token |
| POST | `/api/scan` | token | 启动异步 WiFi 扫描 |
| GET | `/api/scan/result` | 无 | 轮询扫描结果 |
| POST | `/api/upstream` | token | 保存并立即连接上游 |
| POST | `/api/apppass` | token | 修改本机热点密码 |
| GET | `/api/shortcuts` | 无 | 读取内置 + 自定义快捷入口 |
| POST | `/api/shortcuts` | token | 保存自定义快捷入口 |
| POST | `/api/factory` | token | 恢复出厂并重启 |
| POST | `/api/debug` | token | 全局劫持 / HT40 开关 |
| POST | `/api/selftest` | token | 启动 DNS 自检 |
| GET | `/api/selftest/result` | 无 | 轮询自检结果 |
| POST | `/api/latency` | token | 启动网关 ↔ 上游延迟测试 |
| GET | `/api/latency/result` | 无 | 轮询延迟结果 |
| GET | `/api/log/dns` | 无 | DNS 查询日志（HTML） |
| GET | `/api/log/http` | 无 | HTTP 请求日志（HTML） |
| GET | `/speed` | token | 分块下载测速 |

## 状态

### GET /api/state

返回全部运行状态。字段：

| 字段 | 类型 | 含义 |
|---|---|---|
| `sta` | bool | 上游是否已连接并拿到 IP |
| `cfg` | bool | 是否已配置上游（`true` = 非配置模式；名字是历史遗留） |
| `ssid` | string | 已配置的上游 SSID（不是当前关联的 SSID） |
| `rssi` | int | 上游信号；未连接时 0 |
| `ap_ip` | string | 本机热点 IP |
| `ap_ssid` | string | 热点 SSID `XDF-Web-XXXX` |
| `sta_ip` | string | 上游分配的本机 IP；未连接时 `"-"` |
| `up_dns` | string | 上游 DNS；未连接时 `"-"` |
| `clients` | int | 当前热点客户端数（最多 4） |
| `uptime_s` / `uptime_min` | int | 运行秒数 / 分钟数 |
| `heap` / `heap_kb` | int | 当前空闲堆（字节 / KB） |
| `min_heap` / `min_heap_kb` | int | 历史最低空闲堆（字节 / KB） |
| `wild` | bool | 当前是否全局劫持 |
| `ht40` | bool | 是否启用 40MHz（实验性） |
| `ver` | string | 固件版本，如 `0.8.0` |
| `extra` | string | 学习到的额外探针域名，逗号分隔 |
| `dns.hij` | int | 被劫持的查询数 |
| `dns.fwd` | int | 转发到上游的查询数 |
| `dns.ans` | int | 上游成功应答数 |
| `dns.tmo` | int | 上游超时数 |
| `dns.cac` | int | 缓存命中数 |

示例：

```json
{
  "sta": true, "cfg": true,
  "ssid": "LEI", "rssi": -52,
  "ap_ip": "192.168.4.1", "ap_ssid": "XDF-Web-1A2B",
  "sta_ip": "192.168.1.197", "up_dns": "192.168.1.1",
  "clients": 1, "uptime_s": 300, "uptime_min": 5,
  "heap": 214000, "heap_kb": 208, "min_heap": 198000, "min_heap_kb": 193,
  "wild": false, "ht40": false, "ver": "0.8.0",
  "extra": "connectivitycheck.gstatic.com",
  "dns": {"hij": 12, "fwd": 142, "ans": 142, "tmo": 0, "cac": 31}
}
```

### GET /api/token

```json
{"t":"9e3779b9"}
```

## WiFi 扫描

### POST /api/scan

需要 token。扫描是异步的：立即返回 `running`，前端轮询结果。
扫描期间热点会短暂切信道，可能影响已连接设备（3–5 秒）。

```json
{"ok":1,"state":"running"}
```

如果驱动直接带回结果则返回 `{"ok":1,"state":"done"}`；启动失败返回
HTTP 200 + `{"ok":0,"err":"扫描启动失败，请重试"}`。

### GET /api/scan/result

```json
{
  "state": "done",
  "nets": [
    {"ssid": "LEI", "rssi": -48, "enc": 1},
    {"ssid": "CMCC-5G", "rssi": -71, "enc": 1}
  ]
}
```

`state`：`idle` / `running` / `done` / `failed`。同名 SSID 只保留信号最强的一个，
按 RSSI 从强到弱排序；隐藏网络（空 SSID）不返回。服务端 15 秒无结果判失败。

## 配置

### POST /api/upstream

保存上游并**立即切换，不重启**。参数：

| 参数 | 必填 | 约束 |
|---|---|---|
| `ssid` | 是 | 1–32 字节，不含控制字符 |
| `pass` | 否 | 空 = 开放网络；8–63 位可打印 ASCII；或 64 位十六进制 PSK |
| `extra` | 否 | 额外探针域名，逗号分隔，规范化后 ≤192 字节 |

不传 `extra` 时**保留**已学习到的域名（欢迎页只提交 ssid/pass，不会清空学习结果）。
传空字符串才是显式清空。返回：

```json
{"ok":1}
```

保存后 `gw::beginUpstream()` 会断开旧上游并重新连接；连上后走 `finishUpstream()`。
若新上游与热点同网段，会在 1.5 秒后重启重新规划 AP 地址。

### POST /api/apppass

修改本机热点密码。参数 `pass`：8–63 位可打印 ASCII，不要 trim（空格也算密码）。
保存成功后 HTTP 先返回，600 ms 后重新下发 AP 配置，已连客户端会掉线。

```json
{"ok":1}
```

### GET /api/shortcuts

```json
{
  "fixed": "Solution 论坛\thttps://solution.sourcex.dpdns.org/\n...",
  "custom": "哔哩哔哩\thttps://m.bilibili.com/\n..."
}
```

`fixed` 是编进固件的内置入口，不能改；`custom` 是用户可改的「我的」一栏。
格式均为 `名称\tURL`，行间用 `\n`。

### POST /api/shortcuts

参数 `sc`：完整的多行文本，格式同上。服务端逐行清洗：

- 必须含 `\t`，名称和 URL 都不能为空；
- URL 只接受 `http://` / `https://`，不能含空白或控制字符，≤128 字节；
- 名称按 UTF-8 安全截断到 32 字节；
- 最多 8 条；任何一行不合法都整体拒绝（不静默丢弃）。

返回保存后的文本：

```json
{"ok":1,"custom":"哔哩哔哩\thttps://m.bilibili.com/"}
```

### POST /api/shortcuts（清空）

提交空 `sc` 可清空自定义入口。

### POST /api/factory

清空 NVS、恢复出厂配置、清 DNS 缓存，0.8 秒后重启。无参数。

```json
{"ok":1}
```

### POST /api/debug

高级调试开关，参数都可选：

| 参数 | 值 | 说明 |
|---|---|---|
| `wild` | `1` / `0` | 全局 DNS 劫持（持久化） |
| `ht40` | `1` / `0` | 40MHz 频宽（持久化，改变时 1.2 秒后重启） |

```json
{"ok":1,"wild":false,"ht40":false,"reboot":true}
```

`reboot` 表示本次调用是否触发了重启。

## 诊断

### POST /api/selftest

启动一次异步 DNS 自检，参数 `host` 可选（默认 `www.baidu.com`，
可传域名或 `http(s)://` URL，自动去掉协议和路径；≤256 字节）。

```json
{"ok":1}
```

### GET /api/selftest/result

```json
{"state":2,"host":"www.baidu.com","ip":"110.242.69.21","ms":9}
```

`state`：`0` 未开始 / `1` 进行中 / `2` 成功 / `3` 失败（含 3 秒超时）。

### POST /api/latency

启动网关 ↔ 上游的 TCP connect 延迟测试，无参数。后台任务依次尝试：

1. 上游 DNS 的 53/TCP（最多两个 DNS）；
2. 上游网关的 80/TCP；
3. `223.5.5.5:443`。

对第一个可达目标连 5 次，每次超时 300 ms，间隔 30 ms。页面应轮询结果接口。

```json
{"ok":1,"state":"running"}
```

### GET /api/latency/result

```json
{
  "state": "done",
  "target": "192.168.1.1:53",
  "port": 53,
  "samples": 5,
  "attempts": 5,
  "min_ms": 2.1,
  "avg_ms": 3.4,
  "max_ms": 5.6,
  "jitter_ms": 1.2
}
```

`state`：`idle` / `running` / `done` / `failed`。失败时 `target` 是中文原因，
例如「上游未连接」「所有目标不可达」。`jitter_ms` 是相邻样本差值的平均。

> 浏览器 ↔ 网关的延迟由 `/diag` 前端自己测（连续 10 次 `/api/state` HTTP 往返），
> 不走服务端接口。

## 日志

### GET /api/log/dns

返回 HTML 页面（不是 JSON），内容为最近 40 条 DNS 查询，`[H]` 表示被劫持。

### GET /api/log/http

返回 HTML 页面，内容为打到网关的最近 24 条 HTTP 请求和总请求数。
Host 截 64 字节、URI 截 96 字节，防止长请求撑爆堆。

## 测速

### GET /speed?kb=2048&t=<token>

分块流式下载指定大小的数据（内容为 `A` 字节），用于测「设备 ↔ 网关」的
服务器路径带宽。

| 参数 | 默认 | 范围 |
|---|---|---|
| `kb` | 1024 | 16–8192 KB |
| `t` | 必填 | CSRF token |

响应 `application/octet-stream`，无 `Content-Length`，分块发送，每块 8 KB。
客户端断开后循环会退出，不会继续硬写把主循环卡死。

## 错误码

| HTTP | 响应 | 场景 |
|---|---|---|
| 400 | `{"ok":0,"err":"参数过长"}` | ssid/pass/extra/host 超长 |
| 400 | `{"ok":0,"err":"参数不合法"}` | SSID/密码校验失败 |
| 400 | `{"ok":0,"err":"密码需要 8-63 位可打印字符"}` | 热点密码不合法 |
| 400 | `{"ok":0,"err":"缺少 sc 参数"}` | 快捷入口 POST 没带 sc |
| 400 | `{"ok":0,"err":"条目格式不对：只接受 http(s)，最多 8 条"}` | 快捷入口有非法行 |
| 403 | `{"ok":0,"err":"token"}` | token 缺失/错误 |
| 403 | `{"ok":0,"err":"host"}` | API Host 不是网关 IP |
| 403 | `forbidden`（text/plain） | 非热点网段 |
| 413 | `{"ok":0,"err":"内容过长"}` | sc 超过 4096 字节 |
| 503 | `{"ok":0,"err":"配置忙，请重试"}` | 保存上游时拿不到配置锁 |

## 兼容性说明

- `/adv` 是 `/settings` 的旧别名，保留只为老书签。
- 旧的 `/saved` 页面已删除。
- `GET /api/shortcuts` 返回的 `fixed` 内容由固件决定，前端不应假设条目数量。
- 页面/接口版本随 `XDF_VERSION` 发布；`/api/state` 的 `ver` 可用来判断固件版本。
