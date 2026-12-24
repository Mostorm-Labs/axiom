# RN Windows Live

## 同机 Codex

### 从画板发送

在已准备 Windows 原生依赖的仓库根目录运行 `./demos/react-native/hosts/windows/build.ps1 -WithCodex -Offline`，将本机 Node 与 MCP 共同放到 Release 目录。部署时复制完整目录，包含 `Bundle`、`AxiomAssets` 和 `CodexLive`。在全新目录中直接运行 `AxiomRNPhysical.exe` 即可从底部发送。要检查启动耗时，可仅在本次进程设置 `AXIOM_RNW_CODEX_DIAGNOSTICS=1`，每次运行在 `%TEMP%\axiom-rnw-turn-<id>.log` 记录阶段、时间和进程退出码。切换笔盘、紧凑布局和绘图光标的入口在左上画板菜单。

在 Windows Demo 构建输出的 `AxiomRNPhysical.exe` 旁准备本机 Live 运行文件。下面的 `$demoDir` 是包含该 exe 的构建输出目录，PATH 中应有 Node 22.14 或更新版本。可用 `--offline` 复用 npm 缓存。支持的 Windows Codex 来自 PATH 中的 `codex.exe` 或 Microsoft Store 已安装的桌面应用，同一 Windows 用户的现有登录态由 Codex 自己使用。

```powershell
python demos/react-native/live-windows/prepare-local-mcp.py "$demoDir\CodexLive" --bundle-node --offline
```

打开画板，在底部居中的输入框描述要绘制的内容，点按 **发送**，或按 Tab 移到发送按钮再按 Enter。文本框里的 Enter 交给输入法和文本编辑。发送为这次绘图授权当前已挂载的画板。绘图时可点按 **Cancel** 撤权，切换画板、Surface 解绑或关闭 Demo 也会结束该次授权。已提交的对象仍可编辑。输入框常态与左右底栏对齐，底部停靠、状态行或触摸键盘占用空间时向上避让。工具、调试或对话框打开时输入框暂时让位。切换外部 Codex 和底部输入框时，先撤销当前入口的授权，等连接释放后再使用另一入口。

每次发送使用一次 `codex exec --json -`、一个新的 loopback MCP 监听端口和新的 Live 授权。只有当前授权目标可通过该次 MCP 调用读取和修改。Windows Job 管理本次 Codex 和 MCP 子进程。Windows Demo 不展示 Codex 的文本输出。

### 从外部 Codex 连接

从 [Windows Demo 的 Release 构建](../README.md#running-the-windows-demo)开始。在同一台 Windows 主机的交互式桌面中，用 Node 22.14 或更新版本准备 Live-only MCP，再给 Codex 单独创建一个 `CODEX_HOME` 并在该目录下登录。

```powershell
python demos/react-native/live-windows/prepare-local-mcp.py C:\Dev\build\axiom\rnw-live\mcp --offline

powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File demos/react-native/live-windows/start-local.ps1 `
  -DemoExe $rnwExe -NodeExe $nodeExe -McpEntry C:\Dev\build\axiom\rnw-live\mcp\dist\rnw-http.mjs `
  -CodexExe $codexExe -ProfileDirectory $dedicatedCodexHome -Port 4187
```

首次缺少 npm 缓存时省略 `--offline`。启动前可在同一命令上加 `-Check`，检查隔离配置、登录和 MCP 工具名单。正常启动创建独立的交互式 Codex CLI 会话。在 Codex 中输入 `/mcp` 检查 Axiom 工具。在 RNW 的画板菜单选择 **Codex 本机连接**，点击 **授权当前画板读写**，等到已连接后关闭面板。画板切换、Surface 解绑和连接中断均要求重新授权。在原画板重新打开控制面板并点击 **撤销画板授权** 即可断开，已提交的图形继续保留。要关闭监听器，结束启动脚本输出的 `McpPid`，RNW 作品可以留在窗口内。

启动脚本为 RNW 和 Codex 分别生成一次性的凭据。WinHTTP 直连 `127.0.0.1`，禁止代理和重定向，验证 Live 监听器对本次随机挑战的 HMAC-SHA256 响应，再走 `axiom-live/1` 原有的 Origin、注册令牌、目标以及 basis 检查。Codex 通过第二个本机端口上的 Streamable HTTP 连接 MCP，可用 `-McpPort` 指定，默认是 `Port + 1`。工具发现和对话共用一个 Live 宿主。凭据仅通过进程环境传递。Codex 预授权仅应用于隔离配置中的工具名单，RNW 启动时仍需要逐板授权。每次调用都绑定当前挂载的 Controller、文档和完整 Surface 身份。撤权停止后续派发，已受理的调用仍可能完成。

此 Windows 本机入口的 `changes` 接受一组 JSON 字符串。每个字符串编码一个完整的 `ScenePatch`。原子新增的结构是 `{action:"add",after:{...}}`。本机入口解码后，现有 SDK 校验完整 basis、形状、属性和值域。

录制前将 Codex 置于左侧，RNW 置于右侧，在空白测试板完成授权并关闭面板。录制画面仅选取这两个窗口。在镜头内提交一次提示词，通过画板上的实时变化观察各阶段。重演时通过画板菜单新建空白板，再授权新板。要保留作品时，原板可以留在本次 Demo 会话的画板列表中。

### 逐形演示

在重新准备 MCP 后，给上面的启动命令加 `-SlowDrawDelayMs 300`。这个可选参数接受 200 到 1000 毫秒，决定每个图形提交前的等待时间。下限为逐形读写保留现有 Live Agent 的请求额度。客户端也可以在单次 `live_draw_slow` 调用中用 `delayMs` 调整。`/mcp` 会额外列出 `live_draw_slow`、`live_draw_progress` 和 `live_draw_cancel`。`live_patch_atomic` 继续将一批形状作为同一次原子提交。

> 请在已授权的空白画板上画一张圣诞夜贺卡，按夜空雪地、松树、彩灯、树顶星、礼物和细雪分层，用 Axiom Live 慢速演示每 300 毫秒按顺序贴一个可编辑图形，遇到中断就停下并说明已完成多少。

每批最多传 512 个尚不存在的新增形状，使用 `live_read` 取得的完整 basis，并把每项 `{action:"add",after}` 编码成 `changes` 中的一个字符串。本机入口检查整批输入，随后逐一使用原 SDK 原子新增接口。每一步重新读回并核对完整 basis、当前授权目标与前一步回执。冲突、切板、断线、撤权或取消会停止后续派发。可在原生面板点击 **撤销画板授权**，也可从本机 MCP 调用 `live_draw_cancel`。请求中断也会停止后续派发。已完成的对象保留，未知的写入不会自动重试。返回 `stopped` 时 `applied` 只包含已有明确回执的对象。

启用慢速演示后，RNW 画板使用与 `live_draw_progress` 同源的进度，在当前视口显示模拟光标与英文状态。点击 **Codex 本机连接 → Hide drawing cursor** 可关闭光标。界面核对当前授权、文档及完整挂载身份，使用 `next.at` 定位下一形状，等待画板呈现 `lastCommitted` 的版本再显示该步的点按。结束、取消、撤权或掉线时收起光标。光标由 Windows 显示层绘制，画板导出仅包含文档内容。

## 设备配对候选

The Windows Demo has a candidate native transport, Controller adapter and
device connection panel. It stays disabled because the native module reports
`loopbackOnly:false` until Windows compilation and isolated transport
qualification succeed; do not change that flag merely to bypass the gate. The
pairing, per-board grant, revocation and stop state machine has been tested with
a simulated native adapter and store.

The Windows Demo can explicitly inspect an already provisioned current-user
client certificate by its SHA-256 fingerprint. The native preflight requires a
valid client-auth certificate and a matching CNG key with no export permissions;
it neither creates credentials nor exposes the private key. A separate optional
probe uses WinHTTP to open and close a TLS WebSocket on loopback after Windows
certificate/name verification and an exact server certificate fingerprint check.
The persistent candidate uses asynchronous WinHTTP with no proxy, redirects
disabled, system TLS validation and exact server certificate pinning. Native
paths are uncompiled and untested on Windows in this workspace. The Demo remains
unavailable for connection regardless of preflight results.

The host supplies `createLiveAgent` from the matching P0 Agent, the attached
public RN Controller, the RN WebSocket implementation and a platform CSPRNG
`newId()` returning a fresh opaque string on every call. No controller internals
or native Session token cross this seam. Configure the local P0 server's exact
Origin and authentication separately; the host must ensure the RN socket sends
that Origin. Do not put the token in a URL, log, test fixture, or persistent
settings. Call `grantLoopback` only after the user explicitly authorizes this
particular board; it grants the Agent read and write access. Call `boardChanged`
before switching or replacing that board, and `revoke` or `close` on consent
withdrawal or teardown. The next grant requires new IDs and consent.

P0 Agent still owns registration, target checks, SDK calls, re-read before
each write, disconnect recovery and no replay of unknown writes. Revocation
closes its connection and fences queued calls, but an already admitted SDK call
can complete. Runtime commit does not mean presentation or durable storage.
File mode is independent and unchanged.

The independent in-memory pairing policy and its limitations are described in
[PAIRING-CONTRACT.md](PAIRING-CONTRACT.md). It is not installed as a security
gate on the P0 server. `tls-host.mjs` separately provides an opt-in Node mTLS
listener bound only to `127.0.0.1` and calls the 49 trusted adapter interface.
An isolated test uses 49 commit `eba5c706fbf581e5f8393e9c0650c60415bf83cd`
with its registration wire handler, real mTLS and a simulated Controller and
store. The test-only store persists across host recreation in memory.
The standalone `demo-live-trusted.mjs` Agent forwards requests to its supplied
public Controller only after the current socket receives the matching trusted
registration confirmation. Its native socket factory is behind the disabled
Windows qualification gate described above.
From the repository root, after installing the MCP package dependencies, run
the wire test against the integrated route with:

```sh
node --experimental-transform-types --test demos/react-native/live-windows/test/demo-live-wire49.test.mjs
```

The native preflight's standalone Windows build entry is
`test/build-native-identity.ps1` from an x64 Visual Studio developer environment;
it does not provision or install certificates.

For isolated Windows qualification, use the same Visual Studio toolset and
Windows SDK as the Demo, a matching SDK install and RNW dependencies. Run
`test/build-channel-state.ps1` and `test/build-native-winhttp.ps1` from that
developer environment. The latter runs a no-network fail-closed test by default.
For its optional loopback cases, start `test/winhttp-fixtures.mjs` with
`AXIOM_TEST_CERT`, `AXIOM_TEST_KEY`, `AXIOM_TEST_CA` and `AXIOM_TEST_MODULES`
pointing to test-only fixture material and the locked `ws` package. Supply its
ports and pre-provisioned client/server fingerprints to:

```powershell
test/build-native-winhttp.ps1 -ClientFingerprint <sha256> -ServerFingerprint <sha256> -EchoPort <port> -RejectPorts @{Redirect=<port>;Handshake=<port>} -DisconnectPort <port> -CancelPort <port>
```

An optional alternate server certificate provides a wrong-peer fixture. The
fixture binds only `127.0.0.1`; neither script installs certificates or changes
system trust. A separately qualified Windows test environment must already trust
the test server chain and contain the selected client certificate/key. Running
these scripts does not build or launch the RNW Demo; use its existing `build.ps1`
after staging matching SDK packages for that separate build check.

The Demo's Windows Credential Manager module stores only a bounded grant
snapshot and uses an exclusive named lease. It has not been compiled or tested
on Windows and does not hold TLS private keys. The caller must provide
pre-provisioned certificates with an accessible non-exportable CNG key.

The mock tests run with `node --test demos/react-native/live-windows/test/*.test.mjs`.
They exercise the actual P0 Agent and a simulated socket and controller. An
test uses the integrated local route with real loopback WebSockets and
simulated device authentication and Controller. From the repository root run
`node --experimental-transform-types --test demos/react-native/live-windows/test/route49.test.mjs`.
The TLS test uses temporary test certificates, verified on both endpoints, and
does not modify system trust. These tests do not verify RN's WebSocket, random
ID provider, native Controller, Windows credential APIs, a physical device, or
a screen. The RN bundle must
also be staged with the matching Agent and required globals before this seam
can be used by the Demo; no new public SDK API or package export is implied.

Pending authorized physical verification: build a matching Windows RN SDK and
Demo, obtain device and board consent, then test wrong device, revocation,
disconnect during a write, reselect/read, edits/readback and PNG screenshot on
the approved device. Do not run those tests against a real large screen without
separate authorization.

To exercise the 49 wire handshake and this host against **real Web SDK/WASM
Controllers** on one Mac, use a separately built matching Web SDK, the integrated
route and its `ws` package, plus a `playwright-core` installation and Chrome executable:

```sh
AXIOM_P1_WEB_SDK=<absolute-web-sdk-js-dir> \
AXIOM_P1_BROWSER_MODULES=<absolute-node-modules-dir> \
AXIOM_P1_CHROME=<absolute-chrome-executable> \
node --experimental-transform-types --test demos/react-native/live-windows/test/real-web-mtls49.test.mjs
```

The test listens only on loopback and creates temporary mTLS certificates. It
uses a Node replacement for the Windows transport, certificate inspection and
both authorization stores; the Controller calls execute in isolated Chrome
against the supplied Web SDK. A write response is intentionally held after the
real Controller commits so revocation can test the unknown-result/no-replay
case. This does not qualify WinHTTP, CNG, Windows Credential Manager, the RNW
native Controller or physical devices. The Demo qualification gate remains off.
