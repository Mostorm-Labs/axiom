# C3 本地集成、灰度与回退记录

状态：**本地候选，尚不具备默认切换或发布资格**。未更改用户入口、插件或系统配置；所有服务仅在测试时监听回环地址，资源和测试凭据均为临时文件。这里的选择器是显式启动工具，不是产品默认入口。它执行一个后端并以该进程替换自身，不代理、缓存或重放 MCP 调用；启动失败和后端退出都不会启动另一个后端。

## 来源与边界

C2 起点 `bdb8cce84368002b433cb41503da1d5de7988afc` 包含配对 `7b94f4e3` 的等价补丁（`git log --cherry-pick --right-only HEAD...7b94f4e3` 为空）。P1 `ee29c649a010a6323a2e2d6be9d1be4cf88ec75a` 经合并进入；W0 `95caf0ad6`、W1 `e177b5821` 和证据 `b7ac3de2e` 依次拣选。合并 `origin/main` 快照 `a7b7be1215610ce353c83e31c60aa5860fec8a92`，不把主线已有 P1 重复加入 PR。冲突仅是 CMake 同位置测试注册，保留两组。

W1 Web 客户端通过宿主 Controller 使用现有 Runtime；Native CLI 的文件 draft 是连接私有 Scene JSON，Runtime 编辑和提交仍走 SDK/OperationEngine，Live registry 只路由并检查 basis，不拥有文档。没有新增 DLL ABI 或 Runtime 私有指针。W0 是候选投影，不代表其生成 schema 已在所有 handler 执行。

## 切换建议和差异

| 平台及路径 | 当前建议和依据 |
| --- | --- |
| macOS arm64 离线文件和 draft | 只允许自愿、隔离试用；原 TypeScript MCP 保持默认。Native 另有 `render_draft`；TS 文件操作启动 Python，Native 进程无 Node/Python 运行依赖。Native 的 framework/CLI 开发包签名为 ad hoc，未公证，SDK 为 `NOT_QUALIFIED`，不能作为发行包。 |
| macOS arm64 本机 Live | 只允许隔离试用 loopback；共享 owner 的真实双板及故障接管已测。默认无监听，必须显式启用且使用临时凭据和严格 origin。共享 IPC 不防同一账户的恶意进程。 |
| Web W1 | 公共 SDK 命令调用经宿主授权，不提供 P1 配对、传输、持久存储；真实 2.8 Controller 和 WASM 测试通过。它不是文件 MCP 的替代，也不应作为远程信任边界。 |
| Windows x64、Linux、Android、iOS/iPadOS | 保持原 MCP；本轮没有目标平台 CLI、ABI/loader、签名、干净宿主及产品场景资格证据。Windows P1 的真实设备身份、凭据存储与同意流程没有在此环境测试。 |
| 远程和可信 TLS | 保持关闭。C2 trusted transport 是单独的 opt-in 构建候选；缺各平台锁定依赖、打包、许可证、loader、设备配对和安全资格。P1 的设备与 board grant 不等同于 C2 的 loopback token。 |

共同点：完整 target 是 session/canvas/connection，名字不是权限；每个目标声明能力，atomic patch 仅在 `scene.patchAtomic` 被声明时可用，不降级为增量写。增量 import/patch 可返回已提交前缀、`failed` 和 `remainingFrom`，draft patch 则原子替换私有草稿；Runtime 回执不证明渲染、持久化或云确认。

错误不可机械一一替换：W1 未授权通常为 `LIVE_ACCESS_DENIED`，C2 对无权/失效目标折叠为 `LIVE_TARGET_UNAVAILABLE`；W1 PNG 错误为 `LIVE_SCREENSHOT_INVALID_OR_TOO_LARGE`，C2 是 `LIVE_SCREENSHOT_INVALID`。两者均有 capability、busy、缺少 read、basis 不符的派发前错误，派发后的断连或未知写返回 `LIVE_WRITE_OUTCOME_UNKNOWN`；W1 对派发后的 Controller 抛错也保守标记未知。P1 和 C2 均在写后消费 basis；不能把各自的错误字符串、草稿 revision 或 target 当成跨后端通用令牌。W0 旧测试的精确工具集合假定了 P0；现在仍校验 W0 描述，并显式检查 P1 增加的 `live_sessions`/`live_select`。

维护成本：Native 的 stdio、WebSocket、IPC、监督和 TLS seam 需要持续维护协议、安全、平台和签名；TS 使用现有 MCP SDK、Node、Python 文件助手和 npm 依赖。已有证据不足以量化长期维护成本，也不足以认定 Native 在所有工具及平台上更快。

## 运行结果与证据身份

2026-12-24，macOS arm64，Node 22.14.0，Chrome 159.0.8154.113；无实际设备或生产数据。Web 与 Native 均为 2.8.0.0，但不是同一源码修订：Web 构建显示 `90089885d5461b2e06f40779e52145d1fc21789b`、dirty=false；WASM SHA-256 `65db491f7a14f89ee28a47ef6c57ee0d30952da8ac5f7f7e6f0b8ef7d4514ace`，JS `277bc719e1685cf0263d6b9ce103e731b195e9aea889b8d99f84619a50625648`，声明 `b6681f6354e311149eda54aab6e98ae18291b288d2713739a0ae57c0e31a28b2`。Native 开发 SDK revision `e2a74e611669b8bd5e34c6d8173e77f91807a6de`、dirty=false、`NOT_QUALIFIED`；CLI 构建自 `90089885d5461b2e06f40779e52145d1fc21789b`，二进制 SHA-256 `e52e14303548fa078112f4316141f2bc262ff3e2df907db671fbcdcd87199926`。之后主线合并仅带来主线改动，新增 C3 改动为选择器、验收和测试；这些产物不宣称是最终 PR head 重建。Semantic Web SDK 从锁定 Store 离线解析，使用预构建 Skia 和 Emscripten 6.0.6。TS 测试的 npm 依赖来自已有本地测试副本，`@mostorm/axiom` 是 2.7 源码验证替身，不是 2.8 已发布 npm 包；Web 实测使用上面的完整 2.8 构建。

| 检查 | 结果及范围 |
| --- | --- |
| Native CTest | 22/22；含 selector、registry、stdio、shared supervisor、W0 draft vectors、文件和 Live loopback。新增 partial response 测试使用模拟 Agent，验证已应用前缀原样返回、basis 消费、再次写在派发前拒绝且没有额外发送。 |
| TS 基线 | 24/24 单元和 6/6 Live contract；W0 Live corpus 1/1。临时 TLS host 配对/撤销等 4/4，实际 TLS wire 注册/撤销 1/1；存储为测试替身。 |
| 双板和故障 | P1 双真实 Web Runtime 隔离、重连和独立撤销通过；Native 解压包的两个真实 Web Runtime 与两个代理通过隔离、强杀 owner、未知结果、显式重新授权、新 target、重读和无自动重放。P1 TLS 使用真实临时证书、真实 Web Runtime 和 Node 模拟 Windows socket/存储，板授权撤销、未知写、另一板隔离和重连通过。 |
| C2 TLS | 用真实临时证书、C2 Registry、两个真实 2.8 Web Runtime 和测试专用 WebSocket/mTLS 桥通过撤销、未知写和重读；桥、设备登记及安全身份不是生产端到端资格。 |
| W1 | 真实 SDK 验证读、写、atomic、PNG 和真实部分提交：首项已应用，第二项 `REJECTED`/`unknown`，`remainingFrom=2`；故障注入的丢响应要求重新读取。 |
| 包和回退 | 临时 ZIP 哈希 `37dd6b416a2e2e97b169d03ec5e4ab84db53ea42f9ebcab1a2e0bb370f93e734`；严格验签、全新解压、网络和子进程受限沙箱、五条 CLI 命令及 PNG 通过；签名负例 7/7。选择器负例 2/2；原生编辑并保存后停止，TS 打开保存文件并核对内容和新 revision，1.196 秒。不是正式签名、公证或发布。 |
| 包与版本测试 | 38/38 Python consumer/native/version 测试。初次 CTest 的 W0/P1 工具集合断言失败，修正集成假设并加入 selector 测试后 22/22。初次 P1 Web TLS 试运行使用 Node strip-only 不支持参数属性，改用 `--experimental-transform-types` 后通过。 |

同机 10 次、相同合成文件、顺序冷进程、不含渲染的比较（毫秒，p50/p95）：Native open 0.192/0.204、save 0.595/0.614、全流程 26.409/27.621；TS open 23.824/24.962、save 20.550/22.779、全流程 158.946/161.140。TS 每次文件操作启动 Python；此小样本不表示 Live、真实大文档、不同平台或长期负载性能。另一个网络/子进程禁用的 Native 10 次独立进程测试，首次图像 p95 93.60 ms，最大单进程峰值 RSS 20,512,768 字节；没有同条件 TS 渲染对照。

## 隔离灰度、回退与复现

选择器接受绝对路径和后端专属参数，例如：

```sh
python3 tools/axiom-cli/mcp/select_backend.py --backend native --native-bin "$NATIVE_BIN" -- --directory "$TEMP_DIR" --target source.axiom.json --output saved.axiom.json
python3 tools/axiom-cli/mcp/select_backend.py --backend typescript --node "$NODE" --typescript-server "$TS_SERVER" -- --directory "$TEMP_DIR" --target saved.axiom.json
python3 verification/native-mcp-c3/selector_drill.py --native-bin "$NATIVE_BIN" --node "$NODE" --typescript-server "$TS_SERVER"
python3 verification/native-mcp-c3/compare_file_latency.py --native-bin "$NATIVE_BIN" --node "$NODE" --typescript-server "$TS_SERVER" --iterations 10
python3 -m unittest verification/native-mcp-c3/test_selector.py
ctest --test-dir "$NATIVE_BUILD" --output-on-failure
AXIOM_W1_WEB_SDK="$WEB_SDK" node --test --test-force-exit verification/web-commands/browser.test.mjs
AXIOM_P0_WEB_SDK="$WEB_SDK" AXIOM_P0_AGENT_PATH="$PWD/packages/axiom-live/index.mjs" AXIOM_NATIVE_BINARY="$NATIVE_BIN" node tools/axiom-cli/live/test_shared_real_web.mjs
```

完整构建参数和隔离 TLS 测试分别见 `verification/web-commands/RESULTS.md`、`verification/native-mcp-c2/README.md`；其他 TS、P1 复现见 `packages/axiom-mcp/package.json` 和 `verification/mcp-p1-sessions/README.md`。P1 真实 Web TLS 测试需 `AXIOM_P1_WEB_SDK`、`AXIOM_P1_WIRE49_DIR`、`AXIOM_P1_BROWSER_MODULES` 及 Node `--experimental-transform-types`；它使用测试证书和替身存储。

回退时停止发新写，等待已知在途请求结束；若发生断连、超时、未知或部分写入，先保留现场并读取实际目标状态，检查可能仍在执行的旧写，人工对照前缀和剩余项。停止当前进程，显式启动原 TS 后端，重新发现/选择目标并读取新 basis；文件场景只在确认保存完成后打开经授权的文件，检查内容及新 revision。禁止把请求或 token 自动转发、重放到另一后端；不能确认旧写已停止时先隔离并由操作者协调。接管 owner 要显式重新授权、Agent 重连并逐客户端重读。上述文件切回步骤已实测；跨后端 Live 自动故障转移从未启用或演练。

未验/阻塞：生产证书与持久密钥、真实 P1 用户授权与撤权、Windows 原生通道及 ABI、Linux/移动平台、跨平台签名和发布、真实远程网络、生产负载和持续内存、同条件 TS Live 性能、原生结果与所有工具的完整行为等价、真实设备和大屏；这些均不能由模拟通过或其他平台证据代替。
