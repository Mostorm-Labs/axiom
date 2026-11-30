# Web Debug Demo

配置 Web/WASM Runtime 时使用仓库锁定的 Semantic 和 Skia SDK，并加上
`-DAXIOM_BUILD_WEB_DIAGNOSTIC_DEMO=ON`。构建 `axiom_js_runtime` 后，
可用 `verification/sdk_web_external/consumer/serve.py` 加载
`<build>/diagnostic-web`，按 AGENTS.md 的局域网 HTTPS 方式打开
`/example.html`，在 **画板 → 诊断** 使用功能。`/diagnostic.html` 是同一页面的兼容入口。
此构建供仓库内诊断使用。

- **导出诊断文件**保存已提交的画板快照、清单中的图片和字体等原始资源、视口、
  画板尺寸、DPR 和构建信息。手势和文本编辑结束后即可导出。
- **导入诊断文件**在新 Runtime 中检查快照和所有资源，校验通过后显示画板。
  新实例的撤销历史重新开始。
- **应用并重开**使用当前画板快照以所选档位开新实例，便于按相同内容测试冷缓存。
  下表的上限由 Runtime 的正式和预览渲染器各自应用，单位是 MiB。

| 档位 | 可选派生缓存 | 共享预算上限 | 单项上限 |
| --- | ---: | ---: | ---: |
| 低 | 32 | 96 | 8 |
| 中 | 128 | 256 | 32 |
| 高 | 256 | 512 | 64 |

选择**画笔 → 激光笔**后，可以在属性区调节**拖尾长度**和**停留时长**。
拖尾长度为 1–10000 画板单位，默认 300。停留时长为 50–10000 毫秒，
默认 1000，表示每段光迹从画出到完全淡出的时间。调整从下一笔开始生效。

## 诊断文件 v1

`.axiom-debug` 容器依次存放 8 字节 ASCII `AXIOMDBG`、4 字节小端
JSON 头部长度、UTF-8 JSON、原生 Snapshot 字节、按头部
`resources` 顺序排列的原始资源字节。头部的 `snapshotBytes` 和
`resources[].byteLength` 划分数据块。单个数据块上限 128 MiB，总文件上限
256 MiB。文件内的 128 位 ID 和 64 位 Generation 按文本传输。

`board-file.mjs` 可在浏览器或 Node 读取容器。原生诊断宿主可将 Snapshot
及头部的文档 ID、revision、frontier 和 digest 提交给现有
`RuntimeComposition::openDocumentFromSnapshot`，使用新实例的资源 token
按 ID 提交资源字节，再应用视口。Snapshot 自带能力要求，资源发布以其中的
manifest 为准。诊断检查点由 Demo 在本地生成。

## 校验

```bash
node --test verification/sdk_web_diagnostic/board-file.test.mjs
node verification/sdk_web_diagnostic/verify-demo.mjs "$AXIOM_DEBUG_DEMO_URL" out/diagnostic-demo/evidence
```
