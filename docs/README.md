# XDFWeb 文档

XDFWeb 把一块 ESP32 / ESP32-S3 变成「强制门户网关」：受限设备连上它的热点后，
系统自己弹出「登录网络」页面；借这个页面可以访问任意网站，流量经 APSTA + NAPT
转发到上游 WiFi。不做 TLS 解密、不做内容代理，所以 HTTPS 证书正常，速度就是 NAT 的速度。

当前版本：**0.8.0**。项目主说明见 [../README.md](../README.md)。

## 文档地图

| 文档 | 适合谁 | 内容 |
|---|---|---|
| [architecture.md](architecture.md) | 想理解/修改内部实现的人 | 启动流程、任务与并发模型、DNS/HTTP 子系统、状态机、已知限制 |
| [api.md](api.md) | 写前端、调接口、做自动化的人 | 页面路由、HTTP API 的参数/响应/鉴权、错误码、curl 示例 |
| [configuration.md](configuration.md) | 改默认值、调容量的人 | 编译期常量、NVS 键、出厂默认快捷入口、日志级别 |
| [build-and-flash.md](build-and-flash.md) | 搭建环境、烧写、发布固件的人 | PlatformIO 环境、烧写/监视命令、合并镜像、GitHub Pages 发布 |
| [troubleshooting.md](troubleshooting.md) | 遇到问题的人 | 串口无输出、boot loop、门户不弹、DNS 失败、Launchpad 报错 |
| [development.md](development.md) | 贡献代码的人 | 目录约定、并发/安全规则、加页面与接口、自测清单 |
| [changelog.md](changelog.md) | 想知道改了什么的人 | 0.8.0 变更记录与 0.8.0 之后的修复 |
| [launchpad/README.md](launchpad/README.md) | 发布 ESP Launchpad 的人 | 发布配置、镜像合并、Pages 工作流 |

给 AI 编码助手的仓库说明在 [../AGENTS.md](../AGENTS.md)。

## 30 秒上手

```bash
# 编译 + 烧写经典 ESP32
pio run -e esp32dev -t upload

# 编译 + 烧写 ESP32-S3
pio run -e esp32s3 -t upload

# 串口日志（115200）
pio device monitor -b 115200
```

烧写后：

1. 连热点 `XDF-Web-XXXX`，默认密码 `xdfweb123`；
2. 浏览器打开 <http://192.168.4.1/>，首次使用会进 `/welcome` 引导连接上游 2.4G WiFi；
3. 配好后设备会收到强制门户，或手动打开门户页开始浏览。

> S3 的日志默认走 **UART 口**，不是 Native USB 口，详见
> [build-and-flash.md](build-and-flash.md#串口与-usb-口)。

## 常用地址

| 地址 | 用途 |
|---|---|
| `http://192.168.4.1/` | 门户首页 |
| `http://192.168.4.1/welcome` | 首次配置向导 |
| `http://192.168.4.1/settings` | 设置（上游 / 热点密码 / 快捷入口 / 高级） |
| `http://192.168.4.1/diag` | 设备能力、测速、DNS 自检、延迟测试 |
| `http://192.168.4.1/about` | 关于与作者信息 |
| `http://192.168.4.1/api/state` | 完整状态 JSON，排障第一站 |

上游网段与热点网段冲突时，AP 地址会自动改为 `192.168.5.1`（或 `192.168.4.1`），
以串口日志 `热点已启动 ... ip=` 为准。

## 文档维护约定

- 行为、接口、默认值、常量发生变化时，同步更新对应文档和 [../README.md](../README.md)。
- 新版本在 [changelog.md](changelog.md) 记一条；别把历史变更堆进主 README。
- 命令、链接、路径必须能在当前仓库里直接验证。
