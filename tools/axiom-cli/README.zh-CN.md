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

包内 `licenses/` 包含 SDK 依赖及 CLI 使用的 nlohmann-json 许可。离线验收覆盖中文文件名与中文内容的读回，但不证明中文字体或字形渲染可用。

## MCP 本地工具

客户端可以通过标准输入输出启动 `./bin/axiom mcp`。不带参数时只使用进程内草稿；需要文件操作时，在可信的绝对目录中显式授权源文件及不同的输出文件，例如：

```sh
mkdir -p "$PWD/画布"
./bin/axiom scene new --output "$PWD/画布/input.axiom.json"
./bin/axiom mcp --directory "$PWD/画布" --target input.axiom.json --output output.axiom.json
```

文件名目前仅允许 ASCII 字母、数字、下划线和连字符，并须以 `.axiom.json` 结尾；目录可包含中文。`create_board`、`query_board`、`open_board`、`check_source` 和 `save_as` 仅访问授权名称；`new_board`、`query_draft`、`patch_board` 和 `render_draft` 操作当前连接的草稿。`save_as` 不覆盖已有文件，源文件不会被原地替换。输出为 Scene JSON，预览为 PNG，不能读写 AXMB。`check_source` 仅比较当时的源文件内容，并非原子替换锁或持久化保证。

每个客户端启动独立进程；revision 不能跨进程使用。请求超时或进程异常结束时结果可能未知，应重新读取并核对状态后再决定操作，不要自动重放。同步 Runtime 调用执行期间无法处理中途取消；取消通知不保证回滚。运行期间无需联网或启动子进程。

输入输出为 Scene JSON 及 PNG，不能读写 `.axiom` / AXMB。patch 和 render 在隔离的 Runtime 中提交并核对对象，最后才发布文件；Runtime 提交不等于持久化或批量原子事务。支持的对象和 patch 变更有限，未知字段、类型、资源缺失及不受支持的变更会明确拒绝。有关精确限制和退出码，请参阅同目录 `README.md`；SDK 版本、修订、清单及文件哈希见 `native-manifest.json` 和 `CLI-MANIFEST.json`。
