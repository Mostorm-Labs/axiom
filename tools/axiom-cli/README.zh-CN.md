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

输入输出为 Scene JSON 及 PNG，不能读写 `.axiom` / AXMB。patch 和 render 在隔离的 Runtime 中提交并核对对象，最后才发布文件；Runtime 提交不等于持久化或批量原子事务。支持的对象和 patch 变更有限，未知字段、类型、资源缺失及不受支持的变更会明确拒绝。有关精确限制和退出码，请参阅同目录 `README.md`；SDK 版本、修订、清单及文件哈希见 `native-manifest.json` 和 `CLI-MANIFEST.json`。
