# Axiom Scene CLI：macOS Apple 芯片本地候选包

需要 macOS 15 或更高版本及 arm64 Apple 芯片。此包为本地开发候选，尚未经 Apple 公证或发布资格验证。打包时和解压后的离线验收均严格校验 framework 与 CLI 签名，但签名验证通过不代表已取得公证或发布资格。无需安装 Node 或浏览器，也无需联网。请先在终端 `cd` 到解压后的目录。

```sh
./bin/axiom scene new --output empty.scene.json
./bin/axiom scene validate examples/scene.json --json
./bin/axiom scene query examples/scene.json --kind text --json
./bin/axiom scene patch examples/scene.json --changes examples/changes.json --output changed.scene.json --json
./bin/axiom scene render changed.scene.json --bounds '0,0,320,180' --output changed.png
cat examples/scene.json | ./bin/axiom scene validate - --json
```

样例是合成数据，包含图形、文字、笔迹和连接线。`--bounds` 依次为左、上、右、下，单位为文档坐标；`--output -` 将 Scene JSON 或 PNG 写入标准输出，错误写入标准错误。输出路径必须不存在；成功结果和错误均为结构化 JSON，错误码为进程退出状态。

源码工作树另提供显式启用的 `axiom project` 候选，用 W5 独占 owner 读写完整 AXMB；它需要 Node、Python 和匹配的 Native SDK，不属于上述独立候选包。通过 `AXIOM_CLI_PROJECT_HELPER` 指定可信源码辅助程序，再用 `inspect`、`add-shape` 或 `transform` 操作授权目录；`--resource` 明确授权外部字体等资源，输出名称必须不存在。具体命令、恢复目录和限制见 [英文说明](README.md)。当前不提供原位保存。

包内 `licenses/` 包含 SDK 依赖及 CLI 使用的 nlohmann-json 许可。离线验收覆盖中文文件名与中文内容的读回，但不证明中文字体或字形渲染可用。

## MCP 本地工具

客户端可以通过标准输入输出启动 `./bin/axiom mcp`。不带参数时只使用进程内草稿；需要文件操作时，在可信的绝对目录中显式授权源文件及不同的输出文件，例如：

```sh
mkdir -p "$PWD/画布"
./bin/axiom scene new --output "$PWD/画布/input.axiom.json"
./bin/axiom mcp --directory "$PWD/画布" --target input.axiom.json --output output.axiom.json
```

文件名目前仅允许 ASCII 字母、数字、下划线和连字符，并须以 `.axiom.json` 结尾；目录可包含中文。`create_board`、`query_board`、`open_board`、`check_source` 和 `save_as` 仅访问授权名称；`new_board`、`query_draft`、`patch_board` 和 `render_draft` 操作当前连接的草稿。`save_as` 不覆盖已有文件，源文件不会被原地替换。输出为 Scene JSON，预览为 PNG，不能读写 AXMB。`check_source` 仅比较当时的源文件内容，并非原子替换锁或持久化保证。

文件和草稿模式的每个客户端启动独立进程；revision 不能跨进程使用。请求超时或进程异常结束时结果可能未知，应重新读取并核对状态后再决定操作，不要自动重放。同步 Runtime 调用执行期间无法处理中途取消；取消通知不保证回滚。上述模式运行期间无需联网或启动子进程。

## 多客户端共享 Live

共享模式须显式启动，默认没有监听。它只监听本机 `127.0.0.1`，不提供远程访问、TLS 或设备配对；服务端为原生进程，不需要 Node 或 Python 运行时。可信启动器应先创建当前用户所有、权限为 `0700` 的目录，并使用其解析后的绝对路径。将独立、不可预测的随机凭据通过私有环境提供给相应进程，不要放入参数、日志或共享目录。IPC 防止其他系统用户访问，不隔离同一账户下的恶意进程。

监督进程需要环境变量 `AXIOM_LIVE_TOKEN` 和 `AXIOM_SHARED_GRANTS`。前者交给获授权的本机 Web Agent；后者是 JSON 数组，为每个客户端指定不同的 `token` 和板权限。每个 token 至少 32 字节；以下仅说明结构，方括号中的值不是凭据：

```json
[{"token":"<客户端独立随机凭据>","targets":[{"sessionId":"<会话标识>","canvasId":"<画板标识>","read":true,"write":true,"revoke":false}]}]
```

在已通过可信环境设置这两个变量后，在解压目录启动监督进程：

```sh
./bin/axiom mcp --shared-supervisor --shared-directory "$AXIOM_SHARED_DIRECTORY" \
  --live-port 4187 --live-origin http://127.0.0.1:5173
```

端口 `0` 可让系统分配端口，`ready` 状态会报告实际端口。Origin 必须与获授权 Web Agent 的页面 Origin 精确一致；Agent 使用 `ws://127.0.0.1:<端口>/` 和上述 Live 凭据显式连接。监督进程的标准输入输出是控制及状态 JSON 行，不是 MCP；保持控制输入打开。每个 MCP 客户端应在单独环境中只获得自己的 `AXIOM_SHARED_TOKEN`，不要继承监督进程的 Live 凭据、完整 grants 或其他客户端凭据，然后运行：

```sh
./bin/axiom mcp --shared-proxy --shared-directory "$AXIOM_SHARED_DIRECTORY"
```

代理的标准输入输出用于 MCP。owner 异常结束后，监督进程最多重启五次，代理只重新初始化连接，不重放工具请求；在途写入可能返回 `LIVE_WRITE_OUTCOME_UNKNOWN`。接管后所有板默认封锁：Web Agent 必须连接新 owner 并取得新 target，可信操作员须向监督进程标准输入发送授权 JSON 行，例如 `{"type":"authorize","requestId":"1","sessionId":"<会话标识>","canvasId":"<画板标识>"}`。授权只恢复原有 grants 内的权限；每个写入客户端都须自行读取新 target 的最新状态和 basis，再决定是否写入。关闭监督控制输入或发送 `{"type":"shutdown"}` 将停止 owner。

输入输出为 Scene JSON 及 PNG，不能读写 `.axiom` / AXMB。patch 和 render 在隔离的 Runtime 中提交并核对对象，最后才发布文件；Runtime 提交不等于持久化或批量原子事务。支持的对象和 patch 变更有限，未知字段、类型、资源缺失及不受支持的变更会明确拒绝。有关精确限制和退出码，请参阅同目录 `README.md`；SDK 版本、修订、清单及文件哈希见 `native-manifest.json` 和 `CLI-MANIFEST.json`。
