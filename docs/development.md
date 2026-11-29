# 开发指南

## 目录结构

```
XDFWeb/
├─ platformio.ini          # 两个构建环境：esp32dev / esp32s3
├─ src/
│  ├─ main.cpp             # setup/loop、BOOT 键、心跳
│  ├─ config.h             # 全部编译期常量
│  ├─ state.h/.cpp         # 全局运行时状态、cfgLock、重启调度
│  ├─ store.h/.cpp         # NVS 读写与输入校验
│  ├─ shortcuts.h/.cpp     # 内置 / 自定义快捷入口默认值
│  ├─ net_gateway.h/.cpp   # AP/STA/NAPT、重连、网段冲突
│  ├─ dns_server.h/.cpp    # 探针劫持、播种、转发、缓存、自检
│  ├─ latency.h/.cpp       # 网关 ↔ 上游 TCP 延迟测试
│  ├─ web_portal.h/.cpp    # HTTP 路由、鉴权、JSON 接口
│  ├─ web_ui.cpp/.h        # 页面、CSS、主题脚本（编进 flash）
│  ├─ logo.cpp/.h          # 头像 PNG 字节（tools/gen_logo.py 生成）
│  ├─ log.h/.cpp           # 串口日志与 WiFi 原因码翻译
│  └─ util.h               # trim / UTF-8 截断 / 域名匹配等纯函数
├─ docs/                   # 文档（见 docs/README.md）
├─ tools/                  # build_launchpad.ps1、gen_logo.py
├─ .github/workflows/      # Pages 自动发布
├─ assets/                 # 头像源图
├─ test/ lib/ include/     # PlatformIO 占位目录（只有 README，无测试）
└─ AGENTS.md               # 给 AI 编码助手的仓库说明
```

## 代码风格

- C++，Arduino-ESP32 3.x；模块用 `namespace`（`gw` / `dns` / `lat` / `web` /
  `store`）暴露最小接口，其余函数加 `static`。
- 缩进 2 空格，行宽尽量 ≤100；文件内先 include 系统/库，再 include 本项目头文件。
- 常量集中在 `config.h`，命名带单位（`_MS`、`_KB`）和用途。
- 注释写「为什么」和坑，不写「是什么」；修 bug 时在注释里保留历史原因
  （例如 `skipName` 压缩指针、`trim()` 对 UTF-8 的 UB）。
- 热路径避免动态分配：DNS 报文、日志用栈缓冲；`String` 只用在配置/页面拼装。
- 用户可见文案用中文；日志 tag 统一 4 字符内（`sys` / `net` / `dns` / `wifi` /
  `web` / `store` / `lat` / `cfg`）。

## 并发规则

| 规则 | 原因 |
|---|---|
| 跨任务读写 `g_rt.cfgExtra` 必须 `cfgLock()` | `String` 扩容换指针，会 use-after-free |
| 播种表、自检状态用 `portMUX` 临界区 | 小结构，不能在里面分配内存 |
| DNS 缓存只由 `dnsTask` 改 | 外部用 `dns::cacheClear()` 置标志 |
| DNS/HTTP 日志用互斥锁 | 跨任务读写 `String` |
| NVS 写盘放在锁外 | 写 flash 慢，不能阻塞 DNS |
| 不在 HTTP 线程调用 lwIP raw API | 会触发 `ESP_LWIP_ASSERT` panic（历史 self-test bug） |
| 共享标志用 `volatile bool` / 单字 | 不需要额外原子；不要共享裸 `String` |

新增跨任务数据时，先决定它归哪个任务所有，再选锁或消息；不要“先共享再说”。

## 安全与输入处理

- 所有 HTTP 请求先过 `guard()`：网段校验、安全头、API Host 校验。
- 改状态接口必须 POST + `tokenOk()`；新增接口照抄现有模式。
- 用户数据进 HTML 用 `htmlEsc()`，进 JSON 用 `jsonEsc()`；前端用 `esc()` /
  `textContent`，不要拼字符串。
- 所有输入先限长再解析：SSID 32、密码 128（接口层）、extra 1024、
  sc 4096、host 256；业务层再校验。
- 域名统一走 `normalizeHost()`（小写、去尾点、拒绝空标签/非 FQDN），
  只学习「近 60 秒确实被本机劫持过」的域名。
- 快捷入口只接受 `http(s)`，名称用 `truncateUtf8()`，不要切断多字节字符。
- 不要用 `String::trim()` 处理可能含中文的字符串，用 `trimAscii()`。
- 探针请求保持「302 到门户」，**不要返回 204**。

## 加功能

### 新增页面

1. 在 `web_ui.cpp` 里加 `const char PAGE_X[] = R"HTML(...)HTML";`
2. 在 `web_ui.h` 里 `extern const char PAGE_X[];`
3. 在 `web_portal.cpp` 加 handler：`guard()` → `send_P(200, "text/html; charset=utf-8", PAGE_X)`，
   需要时加 `Cache-Control: no-store`。
4. `server.on("/x", HTTP_GET, handleX);` 注册路由。
5. 从导航/设置页加入口；更新 [api.md](api.md) 的页面表。

### 新增 API

1. 写 handler：`guard()` → 改状态再加 `tokenOk()` → 限长 → 校验 → 执行。
2. 返回统一 JSON；错误用 `{"ok":0,"err":"..."}`。
3. 在 `web::start()` 注册；注意同路径的 POST 要注册在 GET 之前。
4. 更新 [api.md](api.md)（参数、响应、错误码）。

### 新增 NVS 配置

1. `store::load()` 读取 + 校验，非法值回退默认；
2. 写接口先校验、后 `prefs.put*`，检查返回值（写入长度）；
3. 需要迁移就保留旧键读取逻辑；
4. 更新 [configuration.md](configuration.md#nvs-键)。

### 新增编译期常量

加到 `config.h`，命名带单位；如果是容量，确认两个环境的 RAM/flash 都还够。

## 测试

当前没有单元测试（`test/` 为空）。最低验证要求：

1. `pio run` 两个环境都通过；
2. 涉及 DNS 解析/压缩指针的改动，用手工构造的报文验证：
   压缩指针应答、普通应答、TC=1、QDCOUNT≠1、超长域名；
3. 真机冒烟（有条件时）：

- 启动横幅、AP 出现、`/api/state` 正常；
- `/welcome` 扫描 → 保存正确密码 → 连接成功；保存错误密码 → 页面报错；
- 门户自动弹出；`/api/log/http` 能看到探针请求；
- `/diag` DNS 自检成功、延迟测试完成；
- 快捷入口中文名不乱码、超过 8 条/非法 URL 被拒绝；
- 改热点密码后客户端能重连；
- 长按 BOOT 5 秒恢复出厂；
- 320px 宽屏和深色模式下页面不溢出。

改动 DNS/NAPT/内存后，重点看 `/api/state` 的 `min_heap` 是否持续下降。

## 提交与发布

提交信息用「类型: 中文摘要」，类型参考现有历史：

```text
fix: 修复 ESP32-S3 Launchpad 镜像 flash mode
feat: 添加延迟测试接口
perf: 扫描改异步、上游重连加退避
style: 调整 320px 下的换行
docs: 补齐 docs/ 文档与 AGENTS.md
chore: 更新 .gitignore
```

约定：

- 一个提交只做一件事；不要把 `.pio/`、`_site/`、生成的 `docs/launchpad/*.bin`
  提交进去（已在 `.gitignore`）。
- 改行为时同步改文档和 [changelog.md](changelog.md)。
- 版本号只改 `config.h` 的 `XDF_VERSION`，并同步 Launchpad 镜像 URL 的 `?v=`。
- 推 `main` 会自动触发 Pages 构建（`src/**`、`platformio.ini`、`docs/**` 变化时）。

发布步骤见 [build-and-flash.md](build-and-flash.md#发布检查清单)。
