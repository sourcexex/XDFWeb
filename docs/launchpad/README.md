# ESP Launchpad 发布

本目录是 [ESP Launchpad](https://espressif.github.io/esp-launchpad/) 的发布配置。
Launchpad 使用 `config.toml` + **整片合并固件**（从 `0x0` 烧写），不是
ESP Web Tools 的 `manifest.json`。

## 文件

| 文件 | 说明 |
|---|---|
| `config.toml` | Launchpad 配置；`image.*` 指向同目录的合并固件 |
| `index.html` | GitHub Pages 根页，自动跳转到 ESP Launchpad |
| `xdfweb-esp32.bin` | 经典 ESP32，4MB，`dio/40MHz`（构建生成，不提交） |
| `xdfweb-esp32s3.bin` | ESP32-S3-N8，4MB 镜像，`qio/80MHz`（构建生成，不提交） |

上级的 `docs/index.html` 是 GitHub Pages 根页，会跳转到 ESP Launchpad。

## 本地生成

在仓库根目录运行：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_launchpad.ps1
```

脚本会：

1. `pio run` 编译 `esp32dev` + `esp32s3`；
2. 找到 PlatformIO 的 `boot_app0.bin`；
3. 用 `esptool merge-bin` 生成两个整片镜像；
4. 输出大小和 SHA256。

生成后可以用本地 HTTP 服务预览（Launchpad 本身是 HTTPS 页面，正式发布仍需
HTTPS 托管；本地只用于检查 TOML 和文件）：

```powershell
python -m http.server 8000 -d docs
```

## 发布到 GitHub Pages

仓库已提供 `.github/workflows/launchpad-pages.yml`：

1. GitHub 仓库 → **Settings → Pages**
2. **Build and deployment → Source** 选 **GitHub Actions**
3. 推送到 `main`（或手动运行 workflow）：

```bash
git push origin main
```

工作流会编译、合并、把 `docs/launchpad` 发布到 Pages，并生成一个跳转首页。
也可以在 Actions 页面手动运行 `Publish ESP Launchpad`（`workflow_dispatch`）。

> 默认的 `github-pages` 环境只允许默认分支部署，**tag 会被环境规则拒绝**。
> 如果要用 tag 发布，先在 **Settings → Environments → github-pages →
> Deployment branch and tag rules** 添加 `v*` tag 规则；否则请用 `main`。

> 如果不用 Actions、而是让 Pages 直接从 `/docs` 分支目录发布，需要把生成的
> `*.bin` 强制加入 Git（它们默认在 `.gitignore` 里）：
> `git add -f docs/launchpad/*.bin`。

发布后地址：

```text
https://sourcexex.github.io/XDFWeb/launchpad/config.toml
https://sourcexex.github.io/XDFWeb/
```

分享给用户的 Launchpad 链接：

```text
https://espressif.github.io/esp-launchpad/?flashConfigURL=https://sourcexex.github.io/XDFWeb/launchpad/config.toml?v=2
```

## 注意

- 必须用 **Chrome / Edge 桌面版**，ESP Launchpad 依赖 Web Serial。
- 首次烧写建议勾选 **Erase flash**；镜像已包含 bootloader、分区表、
  `boot_app0` 和应用。
- 如果自动进入下载模式失败：按住 **BOOT**，点 **RST**，松开 BOOT 再连接。
- 如果 fork 了仓库，修改 `config.toml` 的 `firmware_images_url` /
  `config_readme_url` 以及 `index.html` 里的跳转地址。
- S3 板是 8MB flash，但镜像只补齐到 4MB；bootloader、分区表和
  3.3MB app 分区都在前 4MB 内。
- 其他 S3 模组（N16R8 等）需要按实际 flash 调整分区表和镜像大小。

### 提示 Image file not found

1. 先直接在浏览器打开固件地址，确认能下载：
   `https://sourcexex.github.io/XDFWeb/launchpad/xdfweb-esp32.bin?v=2`
2. 用带 `?v=2` 的新 Launchpad 链接，或开无痕窗口，避免旧 404 被缓存。
3. 如果浏览器能下载，但 Launchpad 仍报错，通常是网络拦截了跨域大文件；
   换网络/代理，或改用 Launchpad 的 **DIY** 页签，把本地合并镜像直接选进去烧。
4. S3 镜像已从 8MB 改成 4MB，减少下载量。
