# ESP32 云控 WiFi 门户（esp32_mini_portal）

跑在 ESP32 上的强制门户（Captive Portal）固件：设备连上热点后自动弹门门户页，
云端按设备授权决定是否放行上网、**放行哪些域名**。单文件 Arduino 工程。

## 架构（v4）

- **数据面 L2 透明桥**：STA 只保持上级 WiFi 链路，客户端 IP/网关/出口全部来自上级 DHCP；
  ESP32 在上级同网段占一个管理 IP 跑门户 + DNS 拦截，放行后的包只在 L2 改 MAC 转发，
  不进 IP 层、不做软件 NAPT。解决了单射频 ESP32 软件 NAPT 的延迟/断连天花板。
- **双态**：上级未连 = 配网态（`192.168.4.1` + AP DHCP）；上级已连 = 桥接态（同网段管理 IP + L2 转发）。
- **云控**：DNS 白/黑名单、使用权、跳转网址、固件升级全部由云端按「设备唯一 ID」下发，
  每 5 分钟自动同步，失败沿用本地缓存离线运行。

## 环境要求

- **Arduino-ESP32 Core 3.x**（代码用到 IDF 5.5 的 L2 rxcb API，Core 2.x 无法编译）
- 开发板：ESP32（经典款，2.4G）
- 串口波特率：115200

直接用 Arduino IDE 打开 `esp32_mini_portal/esp32_mini_portal.ino` 编译烧录，无需额外库
（HTTPClient / WiFiClientSecure / Update 都是核心自带库）。

## 工作流程

1. 上电开启热点 `Free-WiFi`，配网后切入 L2 桥接态。
2. 设备连热点 → 系统弹门门户页（首页「通往外部世界」）。
3. 首次使用：通过串口 `SET CLOUD=<url>` 写入云控接口地址，设备立即同步。
4. 云端没有该设备时会自动建档、**默认关闭使用权**；首页按钮灰显并提示
   "暂无使用权，请联系管理员为本设备分配使用权。"
5. 管理员在云端管理台配置授权、跳转网址、白/黑名单 → 设备每 5 分钟自动同步，无需重启。
6. 有使用权后点「通往外部世界」→ 解锁 DNS 并 302 跳到云端下发的网址。

## 云控接口

固件请求：`GET <云控地址>?dev=<设备ID>`

返回 JSON：

```json
{
  "authorized": true,
  "allow": "a.com,b.com",
  "block": "youtube.com,facebook.com",
  "url": "https://example.com/",
  "fw": "4.1.0",
  "fwforce": false,
  "fwurl": "https://your.domain/fw.bin"
}
```

| 字段 | 含义 |
| --- | --- |
| `authorized` | 使用权开关，`false` 时设备禁止放行/跳外网（默认） |
| `allow` | 白名单（逗号分隔域名及子域名）；空 = 不限制 |
| `block` | 黑名单（始终优先）；空 = 不屏蔽 |
| `url` | 放行后跳转目标，云端配置，本地不设置 |
| `fw` / `fwurl` | 最新固件版本/地址；管理台上传固件后自动发布到 `/fw.bin` |
| `fwforce` | 强制更新：联网后直接升级并重启；非强制则首页弹窗让用户确认/取消 |

判定顺序：未授权 → 全劫持；已授权 + 探测域名 → 本地应答（保持 CNA 弹窗）；
命中黑名单 → NXDOMAIN；白名单非空且不在名单 → NXDOMAIN；其余 → 真实转发。

> 白/黑名单是 **DNS 层软限制**：挡不住直连 IP、客户端自带 DoH、已缓存解析。硬隔离请在上级网络做。

### 线上实例

- 云控接口：`https://portal.yuelunovo.dpdns.org/config`
- 管理台：同域 `/admin?key=<ADMIN_KEY>`（密钥已存为 Worker secret，不在仓库里）
- 固件下载：同域 `/fw.bin`
- 设备默认已写入上面的云控地址；如需改用串口 `SET CLOUD=https://portal.yuelunovo.dpdns.org/config` 覆盖

> **必须用自定义域名，不要用 `*.workers.dev`**：后者在国内被 DNS 污染、直连超时。
> `portal.yuelunovo.dpdns.org` 已开启 CF 橙云代理（CNAME → Worker，proxied），国内可直连。

`cloudflare-worker.js` 是完整的单文件云控服务（设备配置 + 跳转网址 + 固件 OTA + 管理台）。

1. Cloudflare 建 KV 命名空间，Worker 绑定变量名 `DEVICE_KV`。
2. 改脚本里的 `ADMIN_KEY` 为随机强密码，贴进 Worker 编辑器部署。
3. 管理台：`https://<域名>/admin?key=<ADMIN_KEY>`。可授权设备、改跳转网址/名单、
   上传固件并发布、设置全局默认跳转网址、导出备份。
4. 已有 `wrangler.toml`（KV 已绑定），改完脚本直接 `wrangler deploy` 更新线上实例。
5. 设备烧录后用串口 `SET CLOUD=<Worker地址>/config` 写入。

接口：`GET /config?dev=ID`（设备拉取）、`GET /fw.bin`（固件下载）、
`POST /admin/set`、`POST /admin/upload?fw=版本`、`POST /admin/global`、`GET /admin/export`。

## 设置界面

首页右上齿轮打开悬浮设置窗（直接访问 `/config` 也可以）：

- **网络**：热点名、扫描 / 手动配网上级 WiFi
- **关于本设备**：芯片、软件版本、CPU/Flash/内存、设备 ID、日志与 OTA 升级入口

云控地址、跳转网址、名单与同步状态不在界面展示，用串口 `SET CLOUD=<url>` / `SYNC` / `SHOW` 管理。

## OTA

在云端管理台上传 `.bin` 并填版本号，固件自动发布到 `/fw.bin`，设备下次同步开始升级。

- 不勾「强制更新」：联网后首页弹窗，用户点「确认」才升级，点「取消」后同一版本不再提示。
- 勾「强制更新」：联网后自动升级，完成后立即重启，无需用户操作。

设备每次同步会上报本机固件版本，管理台设备列表可查看。串口也可 `OTA` / `OTA=<url>`。
升级流程：HTTPS 下载 → 校验大小 → 写入 Flash → 重启。期间请勿断电。

## 配置与持久化

- 跳转网址缓存/热点名/WiFi/云控地址/名单/固件地址写入 NVS，断电不丢。
- **使用权不落盘**：重启后必须重新从云端拉取授权，撤销授权立即生效（安全设计）。
- 上级 WiFi 连接成功才落盘；密码错误在配网页直接提示，另有「执意保存」按钮。

### 串口命令（115200）

```
SET URL=<url>          应急覆盖跳转网址（云端同步后失效）  SET STA=<ssid> / SET PASS=<pass>   改上级 WiFi
SET CLOUD=<url>        改云控地址（空=禁用）  SYNC                           立即云控同步
OTA / OTA=<url>        OTA 升级           SHOW / SCAN / RETRY / LOCK
LOG=1|0  详细DNS日志    SEED=1|0|?  播种调试   RESET 恢复出厂   REBOOT 重启
APCH=auto|fixed        AP 信道策略
```

## 稳定性修复记录

单射频 AP_STA + L2 桥的已知坑均已处理：AP 信道自动跟随（串口可回滚）、
客户端数上限 4、AP_STOP 看门狗、受控直连重连（不盲扫）、DNS 热路径零堆分配、
云控名单临界区快照（避免跨核 String 堆锁反转）。

> 旧版软件 NAPT 固件备份在本地 `esp32_mini_portal_napt_backup.ino`，桥接版备份在
> `esp32_mini_portal_bridge_backup.ino`（均不在本仓库）。

## 来源

独立固件分支；DNS 竞速、core0 任务、客户端播种等做法借鉴了 [XDFWeb](https://github.com/sourcexex/XDFWeb) 项目。
