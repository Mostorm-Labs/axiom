# Web Demo 诊断验证

使用[独立 Web Demo](../../demos/README.md) 里的 `example.html`。在画板左上角打开菜单，再选择「诊断」。面板读取当前生效预算，提供显式诊断档位，也能恢复统一默认值。点击「应用并重开」会保留当前画板内容与视口，撤销历史从新会话开始。

验证脚本使用标准 SDK，在独立页面模拟不同平台、小屏、缩放、低内存及缺失设备信息，逐项核对新建和快照恢复的可选、共享和单项限额。默认值分别为 512、1536 和 64 MiB。显式选择 `high` 或 `low` 时使用相应诊断档。模拟只验证选档，不代表真机性能或剩余可用内存。

导出的 `.axiom-debug` 文件包含完整 Snapshot、资源和相机信息。内置字体使用 SHA-256 引用，外部资源随文件保存。输入支持旧版和新版诊断文件。导入使用面板选择的目标档位。校验或恢复失败时保留当前画板。

```sh
node --test verification/sdk_web_diagnostic/board-file.test.mjs
node verification/sdk_web_diagnostic/verify-demo.mjs "$AXIOM_WEB_DEMO_URL" out/diagnostic-demo/evidence
```

普通 Web Demo 的启动方式见根目录 AGENTS.md。可以给验证设置 `CHROME_EXECUTABLE`。
