# Axiom MCP 本地开发原型

`@mostorm/axiom-mcp` 是独立 npm 包，提供 stdio MCP Scene JSON 草稿服务和供宿主明确接入的实时工具。它依赖 SDK 正式包 `@mostorm/axiom` 的根导出，而不依赖 MCP 自身或仓库源码。文件草稿是交换格式，不是 `.axiom` 项目、Axis 持久化或 Runtime 的替代；提交到实时画板必须经过 SDK Runtime。

**正式发布**随 SDK 稳定版执行。完整验证使用同一提交、同一 Build 的 Web SDK，在临时目录安装并测试，打包时恢复正式的 SDK 依赖范围。Web npm 发布成功后才能发布通过校验的 MCP 包。MCP 独立维护版本，包内容变化必须更新版本。源码锁文件中的 SDK 占位条目不作为已发布的凭证。

## 文件草稿

使用 Node.js 22.14+ 和 Python 3。Windows x64 文件模式需在 PATH 的绝对目录中提供受信的 64 位 CPython 3.12+（`python.exe`）。POSIX 继续使用 `python3`。两个包发布并配置可访问的 npm registry 后，可运行 `npm install @mostorm/axiom-mcp`。以下为发布后的客户端配置示例，替换授权目录，按需自行配置。

```json
{
  "mcpServers": {
    "axiom": {
      "command": "npx",
      "args": ["-y", "--package=@mostorm/axiom-mcp@0.7.1", "axiom-mcp", "--directory", "/绝对路径/授权目录", "--target", "source.axiom.json", "--output", "result.axiom.json"]
    }
  }
}
```

目录必须存在，源和输出必须是不同的简单文件名。省略 `--output` 时 `save_as` 明确拒绝。只在明确授权且不被其他进程修改的目录和目标上运行。并发修改时不保证读到原子快照。

- POSIX 以设备号和 inode 固定目录，使用 `dir_fd` 和 `O_NOFOLLOW`。
- Windows x64 使用本地盘符绝对路径和规范目录名。随包的 Python 助手通过标准库调用 Windows 句柄接口，固定卷序列号和完整文件 ID，逐级拒绝重解析点。读取拒绝非普通文件和多硬链接，目标和输出不能仅大小写不同。不要使用 UNC、设备名、短名或目录联接。两个平台均限制为 8 MiB，拒绝非法 UTF-8 和重复 JSON 键。Windows 文件模式不需要安装 Native CLI，也不提供 W5 工程宿主。

- `new_board` 创建内存空草稿；`open_board` 加载并校验源文件，返回草稿、会话 revision 及源文件内容 SHA-256。`query_draft` 可按 ID 查询；`query_board` 读取源文件。
- `patch_board` 接受当前 revision 和有序的 `add`、`update`、`remove` 数组，值采用 SDK Scene JSON 对象。更新和删除需要完整 `before`，更新需相同 ID；旧 revision 和内容冲突拒绝。完整草稿经过 Web SDK 根入口的校验后一次性替换内存状态，失败不修改草稿；同值增加/修改和已不存在删除返回逐项幂等状态。校验不保证 Runtime 字体、导入或渲染成功。
- `save_as` 只创建启动时授权的新输出。助手在目录句柄下写入和同步临时文件，POSIX 使用排他硬链接，Windows 使用相对已核验目录句柄的无覆盖重命名。现有名称一律拒绝覆盖。写入响应丢失或返回 `FILE_WRITE_OUTCOME_UNKNOWN` 时先停止旧写者并只读核实输出和临时文件，不自动重放。成功不保证断电耐久。
- `check_source` 对比 `open_board` 返回的版本与当前源文件字节，便于发现外部变更；它不是原子替换租约。此原型不提供覆盖保存，因而不会用先检查后覆盖冒充并发安全。`create_board` 只排他创建授权的空源文件。

草稿 revision 是进程内令牌；重启、重新打开、新建后旧值失效。外部编辑源文件不会自动合并到草稿；调用者应检查版本并重新打开、解决冲突，再另存新文件。`new_board` 和 `open_board` 替换当前草稿，调用者须先保存需要保留的内容。

## 实时宿主

宿主从 `@mostorm/axiom-mcp` 导入 `createLiveBridge` 和 `registerLiveTools`，显式传入 SDK controller 和每次检查的授权函数，注册 `live_read`、`live_import`、`live_patch` 和 `live_screenshot`；宿主负责绑定操作者、画板身份和生命周期。截图调用公开的 SDK PNG 导出并返回图像和 generation，最大 8 MiB。它不发现 Runtime，不启动远程服务，也不自动连接现有桌面画板。SDK basis 含完整目标与 generation；SDK 检查陈旧、冲突，原样返回逐项结果及部分失败，未知结果必须先重新读取而非自动重试。适配器只串行化经过自己的调用；用户输入仍由 Runtime 协调。撤权阻止后续调用，不取消已开始的操作。成功是 Runtime 提交，既不表示已展示也不表示已持久化。

`live_project_basis` 可读取工程对象索引与资源摘要，避免将图片等内容压缩成 Scene JSON；`live_project_create_shape` 和 `live_project_transform` 使用该客户端刚读取的完整 basis，分别创建图形或变换已有对象。每次写入消费 basis；授权、重连、撤销和未知写处理继续遵循 Live 规则。W5 Headless owner 在响应前保存本地检查点，普通浏览器 Runtime 不自动承诺文件持久化。这些操作是有限的工程编辑能力，并非完整的任意对象编辑器。

SDK 的根对象索引不支持层级文档时，`live_project_basis` 返回 `index:null` 和 `indexStatus:"unsupported"`，但仍提供完整 basis 与资源摘要；若支持查询，还会单独返回 `visibleIndex` 中的可见对象 ID 和类型，可用于编辑。可见场景并非完整对象索引，也可使用从可信宿主另行取得的 ID。

W5 独占受管工程可调用 `live_managed_info` 读取工程身份和已保存版本，再凭该客户端新读取的 `live_project_basis` 及完整版本调用 `live_managed_save`。版本冲突返回 `{"status":"conflict"}`；外部工程返回 `{"status":"saveAsRequired"}`，需另存或经可信管理通道显式导入受管副本。租约不暴露给 MCP；断连后的未知结果必须回读核对，不得自动重放。

支持 W16 的显式 Live Agent 可使用 `live_intent_begin`、`live_intent_preview`、
`live_intent_transform`、`live_intent_insert`、`live_intent_read` 和
`live_intent_finish`。每次调用先取得新的 `live_project_basis`；预览只返回
父坐标矩阵，不提交或展示像素。变换和根图形插入各自原子提交，多次提交共享一项
Runtime History，整组不保证跨批原子性。调用者提供非零、唯一的 groupId 和 batchId；
MCP 会话将它们绑定到私有 Runtime 组，其他会话不能复用。断线或响应丢失后重新选择目标、
读取 basis 并查询已知批次，绝不自动重放。组回执只在当前 Runtime 生命周期中保留；
重启后查询不到不代表先前未提交。授权撤销及重新授权会使旧会话组失效。详见
[SDK 契约](../../sdk/api/scene-json.md)和 [Live 协议](../axiom-live-protocol/contract.md)。

实时内容可以包含尚未保存的用户修改；文件模式只看到已写入的文件。

### 本机 Live RPC（P0）

也可显式启动独立的 stdio Live 模式，由本机浏览器 Agent 连接该服务；不提供远程或 LAN 访问。需要先安装匹配 SDK 的 MCP 依赖并运行 `npm run build`：

```sh
export AXIOM_LIVE_TOKEN="$(node -e 'process.stdout.write(require("node:crypto").randomBytes(32).toString("hex"))')"
node dist/server.js --live-port 4187 --live-origin http://localhost:5173
```

令牌通过安全的进程外途径交给获得用户授权的 Agent，不放在 URL、共享文件、日志或命令行中。`--live-origin` 必须与 Agent 页面 Origin 精确匹配，HTTP 和 HTTPS 彼此不同；监听器只绑定 `127.0.0.1`。`--live-port 0` 可分配临时端口并在 stderr 打印；`--live-read-only` 禁止所有写工具。选择文件模式仍使用原有 `--directory` 和 `--target` 参数，不会启动 Live 监听器。

客户端使用 `live_targets` 获取 `{sessionId,canvasId,connectionId}` 并传给 `live_read`、`live_import`、`live_patch`、`live_patch_atomic` 或 `live_screenshot`。同一目标只允许一个在途调用，不排队：额外调用返回确定未派发的 `LIVE_BUSY_NOT_DISPATCHED`。每次写之前都须先成功 `live_read`，并原样传入完整 basis；写一经派发即消耗该 basis。未读或 basis 不匹配分别返回 `LIVE_READ_REQUIRED_NOT_DISPATCHED`、`LIVE_BASIS_MISMATCH_NOT_DISPATCHED`。

多会话场景可用 `live_sessions` 列出当前已连接会话及画板，再用 `live_select` 验证选中的完整目标；后续每个工具仍须显式传入返回的目标，不设置全局当前画板。会话随最后一个画板断开而从列表消失，重连后必须重新选择新的 connectionId 并读取 basis。Agent 可在注册中提供 `sessionName` 和 `canvasName` 作为不可信的展示标签，允许重名；身份和授权只使用完整目标，声明的 capabilities 也不能替代宿主授权或服务端只读策略。此列表只包含已明确授权并注册的目标，不发现其他画板。

嵌入式多客户端宿主可从包根入口导入 `LiveRpcServer` 和 `registerLiveRpcTools(server, rpc, {allow(target, permission)})`，为每个 MCP server 单独提供同步策略。`permission` 为 `read`、`write` 或 `revoke`，只有严格返回 `true` 才允许；缺失或抛错均拒绝。列表按读权限过滤，未知、失效与无权目标统一报告 `LIVE_TARGET_UNAVAILABLE`。该策略不替代底层连接或画板授权；标准单客户端 stdio 显式使用兼容策略，仍受原有只读和 Agent 授权约束。

`live_revoke` 立即阻止新派发、关闭连接，并在该进程生命周期内禁止该目标重新注册。撤权目标、未知目标与旧连接统一返回 `LIVE_TARGET_UNAVAILABLE`，以隐藏目标状态；已派发的写无法撤回，可能完成。`live_patch_atomic` 仅可在 Agent 宣告对应能力时调用；常规 patch 和 import 仍可能部分成功。已派发写入断线、超时或 Agent 报错返回 `LIVE_WRITE_OUTCOME_UNKNOWN`，绝不自动重放；超时请求占用在途槽位直到迟到响应或连接关闭。重新读取 basis 和实际内容后，再由调用者决定是否重试；读取本身不能证明旧操作已停止，SDK 仍须校验 basis。Agent 的连接 ID 每次变化，旧 ID 不可复用。

握手须符合仓库 `packages/axiom-live-protocol/contract.md`；消息上限 12 MiB、PNG 解码后上限 8 MiB，每秒最多 100 次调用或入站消息、每目标最多一个在途请求、最多 16 个连接。协议及安全措施为本机集成候选，令牌持有者可注册目标，务必只授予用户明确选择的可信 Agent 和精确的可信页面来源。Runtime 提交不代表展示或 Axis 持久化。

### 可选 Streamable HTTP 网关

根导出 `startLoopbackGateway` 和 `startSecureGateway` 仅在宿主显式调用时监听；现有 stdio 和本地 Live 入口默认行为不变。网关只路由，浏览器的 SDK Controller 持有文档并通过 W1 `createWebCommandClient` 执行。`startLoopbackGateway({origin,browsers,clients,port?})` 固定绑定 127.0.0.1；`startSecureGateway({...options,host,publicHostname,tls:{key,cert}})` 使用宿主提供的证书、私钥和明确的监听地址，要求 TLS 1.2 或更高。宿主须确保 DNS 与证书匹配，并保护传输和证书；网关不信任代理转发的身份、Host 或 Origin。

宿主为每个浏览器生成独立、高熵的 secret，并提供 `{token,peerId,sessionId,canvasId,permissions}`；每个 MCP 客户端提供不同的 `{token,targets:[{sessionId,canvasId,permissions}]}`。令牌为 32–256 个 ASCII 字符，使用 Bearer token 字符集，建议使用至少 32 个随机字节的 base64url 或十六进制编码；长度校验不证明熵。`permissions` 是明确的 `read`、`write` 或 `revoke`，浏览器须有 `read`；同一 session/canvas 不允许由多个浏览器凭据注册。身份和授权由宿主在发放凭据前建立，名称只是可重名的不可信显示值。每个完整目标还含网关生成的 `connectionId`；旧连接、其他用户目标和未授权画板不可访问。MCP 每次 HTTP 请求都需该客户端的 Bearer 凭据，MCP 会话不能跨凭据使用；浏览器在 WebSocket 首帧认证，随后进行可信注册，令牌不放在 URL。浏览器 Origin 必须精确等于配置，HTTP 请求如带 Origin 也必须匹配，Host 必须是配置的地址和实际端口。

这些 secret 是宿主管理的静态凭据，不是 OAuth、身份提供商或生产级凭据发放机制；MCP HTTP 授权规范建议 OAuth，而此候选尚未实现 OAuth 发现、令牌签发、过期或轮换。不要把回环入口代理到网络，也不要把 TLS 入口视为完成生产部署：宿主仍须负责可信身份、每用户配对、密钥安全传递、有效期、授权存储和运维防护。泄露凭据者可冒充持有人；Origin 不是身份认证，同源恶意脚本可使用该页面的授权。网关内存不持久化 grant，重启必须重新建立；不代表隔离恶意本机进程或可靠防御拒绝服务。

对每个 MCP 会话和完整目标分别维护一次性读取 basis；每次写都须由该会话先读取，传回完整 basis，派发后即消耗。SDK 和 Live RPC 继续核对完整版本与所有权；同目标有一个在途请求，普通 patch/import 可能部分提交。`gateway.revokeClient(token)` 撤销该客户端全部会话并关闭在途 HTTP 响应；`revokeBrowser(token)` 同步断开并禁止该浏览器重新注册；`disconnectBrowser(token)` 仅中断连接、允许同一授权浏览器重连；`close()` 关闭所有资源。用户本地撤权、切板或卸载时还须同步 `agent.stop()`。已派发写不能撤回，断线、超时、撤权或 Agent 报错后的结果可能未知；HTTP 流被撤销时客户端可能只看到连接错误。不要自动重放，先重新选择新 connectionId、读回并由调用者决定；读回本身不保证旧操作已停止。成功不代表展示、持久化或云端确认。

浏览器宿主示例（在用户明确选择目标并授权后调用，`controller` 是该画板现有的 public SDK Controller）：

```js
import {createWebCommandClient} from '@mostorm/axiom';
import {createLiveAgent} from '@mostorm/axiom-live';
const agent = createLiveAgent({controller, commands:createWebCommandClient(),
  sessionId, canvasId, authorize: permission => currentGrantAllows(permission)});
agent.start({url: agentUrl, token: browserSecret, gateway:true}); // wss: or loopback ws:
// Before switching boards or withdrawing consent:
agent.stop();
```

仓库及安装包中的 `dist/gateway-example.js` 是独立回环宿主，读取临时进程环境 `AXIOM_GATEWAY_ORIGIN`、`AXIOM_GATEWAY_SESSION_ID`、`AXIOM_GATEWAY_CANVAS_ID`、`AXIOM_GATEWAY_BROWSER_TOKEN`、`AXIOM_GATEWAY_CLIENT_TOKEN`；在已构建包内运行 `node dist/gateway-example.js`，它只输出端点而不输出凭据。通过可信渠道分别向浏览器和 MCP 客户端提供对应 secret；在客户端进程设置相同 session/canvas、客户端 secret 和 `AXIOM_GATEWAY_MCP_URL`，运行 `node dist/gateway-client-example.js` 可发现、精确选择并读取画板。两个示例不提供用户界面、持久授权或凭据分发。完成后停止服务并销毁临时凭据。

约束：最多 16 个浏览器连接、32 个 MCP 会话、每个目标一个在途请求；帧和请求上限 12 MiB、PNG 上限 8 MiB，没有打开的 HTTP 流且空闲 15 分钟的 MCP 会话会被清理。独立 MCP Server/transport 绑定每个会话；锁定的 `@modelcontextprotocol/sdk` 为 1.32.3，高于官方跨客户端串线修复版本 1.26.0。浏览器使用 `@mostorm/axiom-live` 0.3.0，MCP 包候选 0.7.1；对应 SDK 2.11.0 开发候选。协议参见 [MCP Streamable HTTP](https://modelcontextprotocol.io/specification/2025-11-25/basic/transports)、[HTTP 授权](https://modelcontextprotocol.io/specification/2025-11-25/basic/authorization) 和 [SDK 会话隔离公告](https://github.com/modelcontextprotocol/typescript-sdk/security/advisories/GHSA-345p-7cg4-v4c7)。

## 复现和证据

`npm test` 构建后测试真实 MCP stdio 客户端、文件安全检查及模拟实时宿主；它不证明真实 UI、Axis 保存重开或远程行为。包外安装验证使用 SDK 候选 tarball 和 MCP 的 `npm pack` 产物，调用安装后的 CLI 创建、保存、重开场景并导入实时入口。此前原生 Runtime 验证见本工作区既有记录；该验证与本次隔离安装测试不同。

`npm run test:contract` 使用真实本机 Server、当前集成的 `packages/axiom-live/index.mjs` 和模拟 Controller 验证撤权、断线、重复 ID、basis 及未知写入；也可设置 `AXIOM_LIVE_AGENT_PATH` 指向隔离目录中的候选 Agent。没有集成 Agent 时该测试明确失败。该测试不使用真实 Runtime 或浏览器。Server 对 Agent 的所有写入错误保守返回 `LIVE_WRITE_OUTCOME_UNKNOWN`，包括 Agent 报告的已知拒绝；必须先读回再决定是否重试。调用 ID 是响应关联标识而非幂等键，发送方不得重复发送写请求。

流程图演示使用真实 MCP 客户端调用本服务，之后用单独的无头 Chrome 和匹配 Web SDK/WASM 渲染：

```sh
node test/demo-create.mjs <新的空输出目录>
node test/demo-adjust.mjs <相同输出目录>
node test/demo-render.mjs <相同输出目录> <匹配的Web-SDK目录> login-final
```

脚本不会覆盖输出文件。`mcp-calls.json` 和 `mcp-adjust-calls.json` 记录真实调用及重开结果；`login-final.axiom.json` 是 MCP 保存的可编辑 Scene 文件；`login-final.png` 是 SDK `exportImage` 的渲染，`login-final-canvas.png` 是无头浏览器画布截图，`login-final-render-evidence.json` 记录 build 和导入数量。这些并非 MCP 截图工具或真实桌面用户交互的证明。当前示例使用 Noto Sans Latin，标签为英文。
### Canonical objects and selection observation

On the opt-in TypeScript Live Gateway, `live_objects` accepts a selected target
and optional exact `objectId`, `parentId` (including null for roots), `kind`,
and `selected` filters. It returns canonical identity and parent-local
transform values, a full basis and a selection revision. The SDK rejects
documents with more than 4096 objects; it does not omit hidden or nested
objects. To modify objects, first call `live_project_basis`, then use
`live_project_transform` with that complete basis. Transform values are world
delta matrices. This is a Runtime commit, not a durability acknowledgement.

`live_selection_subscribe` creates a per-MCP-session token and returns an
initial snapshot. `live_selection_poll` returns `unchanged`, a `delta` with
added and removed root IDs when one selection revision was observed, or a
`resync` with reason `gap` and a full current snapshot when revisions were
missed. This is a pull observation, not a retained event journal: it cannot
replay changes between polls or across disconnects. A new connection starts
with a new snapshot. Each session holds at most 16 tokens; no per-subscriber
event queue or background polling blocks edits. `live_selection_unsubscribe`
releases a token. Revocation, connection replacement, and session close fence
old tokens; hosts must stop the Agent when they revoke or switch boards.
The W12 Headless owner additionally fences an old observation token when its
authorization epoch changes even if the socket stays connected.
Native CLI Live supports object query but does not yet expose these selection
observation tools. These endpoints do not change the default MCP entry point.

```js
const target = JSON.parse((await client.callTool({name:'live_targets',arguments:{}})).content[0].text)[0];
const watch = JSON.parse((await client.callTool({name:'live_selection_subscribe',arguments:{target}})).content[0].text);
const event = JSON.parse((await client.callTool({name:'live_selection_poll',arguments:{subscription:watch.subscription}})).content[0].text);
// On event.type === 'resync', replace the local selection with event.state.
await client.callTool({name:'live_selection_unsubscribe',arguments:{subscription:watch.subscription}});
```
