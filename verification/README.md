# Axiom Verification Workspace

这是 G0 验证基础的受控工作区。它是验证工具、语料和 Evidence 的仓库边界，不是
Axiom 产品 Runtime，也不是产品公共 ABI。

## 当前实现边界

`GT-G0-01..07` 已依次建立 TypeScript workspace、目录 ownership、workspace manifest、13 份
Platform/Protocol schema、协议包、Reference Runner、scripted adapter/transport、56 条 protocol
vectors，以及共享 CLI 与 protocol CI gate。任务状态和 commit-bound Evidence 以
`docs/planning/GATE_TASK_TRACKER.md` 为准。

`GT-G0-10` 已增加 Web reference adapter：它只负责 browser/WASM host facts 和 normalized
observation，不读取 expected 或判定 PASS/FAIL；Web Arc-only 场景按共享 contract 输出 N/A。

`GT-G0-11` 已增加 Windows native reference adapter：它只负责 Win32/D3D12 profile、host/surface/device
generation、DPI/metrics、pointer history normalization、Arc ownership 和 stale-scope facts，不读取
expected 或判定 PASS/FAIL。macOS host-side 只验证可移植 logical contract；真实 Win32/D3D12 编译、28 个
Windows 场景和物理 Evidence 已在 Windows runner 上完成，`GT-G0-11` 已记录为 `Pass`。

下列内容仍由后续任务负责，不由共享 CLI 的存在提前声明完成：

- `GT-G0-12` 已增加 Android Activity/View/JNI instrumentation adapter：它只负责 Android surface/device
  generation、MotionEvent history 到 `PointerSampleBatch` 的事实归一化和 Arc ownership observation；
  Shared Runner 仍负责 expected/comparator。Hosted emulator 与 physical Android device 的 Evidence 必须
  分开记录，emulator 不得冒充 physical PASS。
- `GT-G0-13` 已增加独立的 iPhone/iPadOS RN/Fabric + ObjC++/Metal facts-only adapter；两端 profile、
  observation 和 Evidence 必须分开，macOS 只保留 shared-core logical conformance。
- `GT-G0-14`：PR CI DAG、Shared Platform Comparator、semantic bootstrap、run-set 与 PR decision，已记录为 Pass；
- `GT-G0-15`：Nightly/Release wiring、Full Run-set、Platform Evidence Index、Platform Release Decision 与 reproducibility contract，已记录 hosted Nightly Pass、Release BLOCKED_AUTHORITY 和 reproducibility Pass；
- `GT-G0-16`：Gate Report schema、G0 aggregator 和 CLI integrity boundary 已实现并验证中；
  当前报告因缺少 physical release authority 保持 `BLOCKED`，且最终实现 commit-bound Evidence 尚待提交后重生成。

## 骨架约定

G3 的 Web/Windows 参考宿主和 G4 的 Runtime 资格验证可按各自预设或手动工作流运行。
旧 ImGui Workbench 只在历史提交中复现。当前的 Win32 文本输入、D3D12 几何与适配、
图像裁剪和 Section 回归使用现有 Runtime 或 SDK 入口。

FC04 的 MSE-15、18、22 曾从测试进程重新调用 CTest。对应的门禁由
`FC04MSEMultiIntent*`、`FC01SelectedActions`、`FC08SectionConsumer`、
`FC03ImageFacade`、`FC05ConnectorFacade`、`FC05ConnectorDragPreview`
和 `FC04MSEHistoryFault*` 直接执行。

- `workspace.json` 是唯一的工作区入口，使用稳定 JSON 顺序和 UTF-8 编码；不写入绝对路径、
  runner 临时状态、机器时间或构建产物 hash。
- `schema/workspace-manifest.schema.json` 只约束工作区 manifest；它不冻结产品 IDL、
  Operation wire format 或 Gate Report schema。
- `tools/validate_workspace.py` 只做结构、路径 ownership 和确定性检查，不执行产品测试，
  也不自动生成 golden expected。
- `npm run validate` 统一加载 13 份 Draft 2020-12 schema、合法 fixture 和负向 meta-tests；
  `npm run build`、`npm run typecheck` 验证 TypeScript workspace。
- 每类语料目录先由 `README.md` 声明 owner 和 expected policy，再由后续任务填充版本化语料。

运行检查：

```text
python3 verification/tools/validate_workspace.py
python3 -m unittest discover -s verification/tests -p 'test_*.py' -v
cd verification
npm run validate
npm run build
npm run typecheck
```

## 按需生成和归档

### Web 资格验证

沿用 Web SDK 的 Emscripten、锁定的 WebGL2 Skia 和 Semantic SDK 配置。
在独立构建目录使用 Ninja，并在 Web SDK 的 CMake 配置命令中加入
`-DAXIOM_BUILD_QUALIFICATION_WEB_HOST=ON`。保留
`-DCANVAS_BUILD_RENDER=ON -DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON`。
此宿主默认关闭，原生构建无需 Emscripten。

```sh
cmake --build "$WEB_BUILD" --target axiom_ink_playground_web
```

在已有测试服务器中提供 `$WEB_BUILD/verification/runtime_qualification/`
的 `index.html`、`web_preview_lifecycle_test.html`、`evidence_worker.js`
和同一次构建的 `axiom_ink_playground_web.js`、`axiom_ink_playground_web.wasm`。
两个页面默认从同目录加载，也可用 `?binary=/build/verification/runtime_qualification`
指定同源构建目录。检查首页 HUD 的 `skia-webgl2` 和生命周期页面的五项 PASS。
该验证宿主同步等待 WebGL 完成，仅用于功能验证，不能用于测量产品延迟。

### G1 语义语料

从仓库根目录运行下列命令，使用固定清单校验全部 90 例。只在输出目录生成
大文件 `inputs/C1-SIZE-HARD-LIMIT.json`。保留的清单、其余输入和来源记录应逐字节一致。

```sh
python3 verification/tools/materialize_g1_04_c.py out/g1-04-c/generated
```

语义测试和观察导出目标构建时自动物化到
`<build>/runtime/semantic/tests/g1-04-c/generated/`。观察导出程序可直接传入
该目录的 `manifest.json`，传入仓库原清单时也会使用构建目录的完整语料。
Python 和 Node 验证使用独立临时目录。

[Ink v2 历史实测证据与离线恢复](evidence/ink-v2.md)
