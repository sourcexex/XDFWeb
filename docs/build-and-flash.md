# 构建、烧写与发布

## 环境

| 组件 | 版本（当前验证） |
|---|---|
| PlatformIO Core | 任意较新版本；VSCode 的 PlatformIO IDE 也可 |
| Espressif 32 platform | `espressif32` 8.0.0 |
| Arduino-ESP32 | 3.3.12 |
| esptool | 5.4.0（由 PlatformIO 管理） |
| Python | 3.11（仅 CI 与 `esptool` 需要） |

Windows 上如果 `pio` 不在 PATH，可直接用：

```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe" run
```

## 目标环境

配置在 [platformio.ini](../platformio.ini)：

| 环境 | 开发板 | Flash | 分区表 | app 分区 | 上传波特率 |
|---|---|---|---|---|---|
| `esp32dev` | 经典 ESP32 Dev Module | 4MB | `default.csv` | 1.31MB | 921600 |
| `esp32s3` | ESP32-S3-DevKitC-1-N8 | 8MB | `default_8MB.csv` | 3.3MB | 460800 |

公共配置：Arduino framework、115200 监视波特率、`esp32_exception_decoder`
异常解码过滤器。

> 其他 S3 模组（N16R8、4MB flash 等）要按实际 flash 修改
> `board_build.flash_size` 和 `board_build.partitions`，否则 8MB 分区表可能烧不进去。

当前固件占用（0.8.0，`pio run` 输出）：

| 环境 | Flash | RAM |
|---|---|---|
| `esp32dev` | 78.7%（1,031,848 / 1,310,720 B） | 22.5%（73,624 / 327,680 B） |
| `esp32s3` | 29.7%（993,680 / 3,342,336 B） | 22.1%（72,448 / 327,680 B） |

经典 ESP32 的 app 分区已用近 80%，加功能时留意别超；S3 空间充裕。

## 常用命令

```bash
# 编译两个环境
pio run

# 只编译一个
pio run -e esp32dev
pio run -e esp32s3

# 烧写（会自动先编译）
pio run -e esp32dev -t upload
pio run -e esp32s3 -t upload

# 串口日志
pio device monitor -b 115200

# 擦除整片 flash（换分区表/排查启动问题时）
pio run -e esp32dev -t erase
```

构建产物在 `.pio/build/<env>/`：

| 文件 | 用途 |
|---|---|
| `firmware.bin` | 应用镜像（普通烧写用） |
| `bootloader.bin` | 二级 bootloader |
| `partitions.bin` | 分区表 |
| `firmware.elf` | 带符号的 ELF，异常解码 / 调试用 |

`docs/launchpad/*.bin` 是合并镜像，由脚本生成，**不提交**（见 `.gitignore`）。

## 串口与 USB 口

ESP32-S3-DevKitC-1 有两个 USB-C：

| 口 | 标签 | 默认能看到什么 |
|---|---|---|
| UART | `UART` / `COM` | ROM 启动日志 + 固件日志，115200 8N1 |
| Native USB | `USB` / `JTAG` | 默认**没有** `Serial` 输出（`ARDUINO_USB_CDC_ON_BOOT=0`） |

当前 S3 构建宏：

```text
ARDUINO_USB_MODE=1
ARDUINO_USB_CDC_ON_BOOT=0
```

因此在代码里 `Serial` 就是 `Serial0`（UART0），日志走 UART 口。**只接 Native USB
时看不到任何输出是预期行为**，不是固件没跑。

如果板子只有 Native USB 口，想从 USB 看日志，在 [platformio.ini](../platformio.ini)
的 `[env:esp32s3]` 里取消注释：

```ini
build_flags = -DARDUINO_USB_CDC_ON_BOOT=1
```

重新编译烧写后：

- `Serial` 变成 USB CDC，日志从 Native USB 输出；
- UART0 的日志改用 `Serial0`（本工程只调用 `Serial`）。

常见“串口没输出”的其他原因：

- 串口工具选错 COM 口，或插拔后 COM 号变了；
- ESP Launchpad / Chrome 的 Web Serial 还占着串口，先关闭该标签页；
- 没有按 RST/EN，错过启动日志；
- 波特率不是 115200。

详细排查步骤见 [troubleshooting.md](troubleshooting.md#串口没有任何输出)。

## 烧写后的首次配置

1. 连热点 `XDF-Web-XXXX`，默认密码 `xdfweb123`。
2. 打开 <http://192.168.4.1/>，未配置时会 302 到 `/welcome`。
3. 点「扫描」选择上游 2.4GHz WiFi，填密码，保存。
4. 保存后**不重启**，原地切换上游；成功会显示「已连接」，失败会直接报错。
5. 之后设备接入热点应自动弹门户；也可以手动打开门户页。

配错了：长按 BOOT 键 5 秒恢复出厂。上游与热点同网段（都是 `192.168.4.x`）
时会自动重启并改 AP 网段，日志里能看到新 IP。

> ESP32 / ESP32-S3 都只支持 2.4GHz。上游是 5GHz-only 时先开 2.4G 或手机热点。

## 合并镜像与 ESP Launchpad

ESP Launchpad 需要**整片合并镜像**（bootloader + 分区表 + boot_app0 + 应用），
从 `0x0` 开始烧写，不是 ESP Web Tools 的 `manifest.json`。

### 本地生成

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_launchpad.ps1
```

脚本会：

1. `pio run` 编译两个环境；
2. 在 PlatformIO 包目录找 `boot_app0.bin`；
3. 用 `esptool merge-bin` 生成两个 4MB 镜像；
4. 输出大小和 SHA256，并校验大小必须是 4MB。

参数：`-OutDir` 改输出目录，`-SkipBuild` 复用现有构建产物。

### 烧写偏移与参数

| 环境 | 偏移 | 镜像参数 |
|---|---|---|
| `esp32dev` | `0x1000` bootloader、`0x8000` partitions、`0xe000` boot_app0、`0x10000` app | `--flash-mode dio --flash-freq 40m --flash-size 4MB --pad-to-size 4MB` |
| `esp32s3` | `0x0` bootloader、`0x8000` partitions、`0xe000` boot_app0、`0x10000` app | `--flash-mode dio --flash-freq 80m --flash-size 8MB --pad-to-size 4MB` |

**必须用 DIO。** 早期 S3 合并镜像用了 QIO，烧录后反复
`rst:0x7 (TG0WDT_SYS_RST)` boot loop；PlatformIO 实际烧写参数是
`dio/80MHz/8MB`，合并镜像必须与之一致。

S3 板是 8MB flash，但镜像只补齐到 4MB——bootloader、分区表和 3.3MB app 分区
都在前 4MB 内，镜像更小、Launchpad 下载更快。

### GitHub Pages 自动发布

工作流：[.github/workflows/launchpad-pages.yml](../.github/workflows/launchpad-pages.yml)

- 触发：推送到 `main` 且改动 `src/**`、`platformio.ini`、`docs/**` 或工作流本身；
  也支持手动 `workflow_dispatch`。
- 步骤：安装 PlatformIO → `pio run` → `esptool merge-bin` → 发布 Pages。
- 首次使用：仓库 **Settings → Pages → Source** 选 **GitHub Actions**。

发布后：

```text
https://sourcexex.github.io/XDFWeb/launchpad/config.toml
https://espressif.github.io/esp-launchpad/?flashConfigURL=https://sourcexex.github.io/XDFWeb/launchpad/config.toml?v=3
```

> 默认 `github-pages` 环境只允许默认分支部署，tag 会被环境规则拒绝。
> 要用 tag 发布，先在 **Settings → Environments → github-pages** 添加 `v*` 规则。

更多 Launchpad 细节（配置字段、Erase flash、DIY 页签）见
[launchpad/README.md](launchpad/README.md)。

## 发布检查清单

1. 改 `XDF_VERSION`，更新 [changelog.md](changelog.md) 和相关文档。
2. `pio run` 两个环境都成功；确认 ESP32 flash 占用没有逼近 100%。
3. 本地跑 `tools\build_launchpad.ps1`，确认两个镜像都是 4,194,304 字节。
4. 提交并推送 `main`，等 `Publish ESP Launchpad` 工作流成功。
5. 打开 Pages 的 `config.toml` 和两个 `.bin`，确认能下载、`?v=` 已更新。
6. 真机冒烟：Erase flash → Launchpad 烧写 → 热点出现 → 门户 → DNS 自检 →
   延迟测试 → 看一段视频。

## 常见构建/发布问题

| 现象 | 原因 / 处理 |
|---|---|
| `pio: 无法将...识别为 cmdlet` | PATH 没有 PlatformIO，用 `~/.platformio/penv/Scripts/platformio.exe` |
| 找不到 `boot_app0.bin` | 先 `pio run` 生成构建产物；脚本从 PlatformIO 包目录查找 |
| `build_launchpad.ps1` 报字符串未终止 | 脚本必须保存为 **UTF-8 with BOM**，Windows PowerShell 5.1 才认中文 |
| 合并镜像烧完 boot loop | 检查 flash mode 是否 DIO、偏移是否与上表一致 |
| Launchpad 报 `Image file not found` | 代理/VPN 干扰大文件下载；关代理、加 `?v=`、无痕窗口，详见排障文档 |
| Pages 部署报环境规则拒绝 | tag 触发被 `github-pages` 保护；改用 `main` 或添加 tag 规则 |
