# NearHub 旧页导入 SDK 接入指南（开发工作树）

这些接口是当前工作树中的候选实现，并非已经发布的 SDK。每个旧页对应一个独立的新文档：宿主读取旧 SQLite、解码 MessagePack、决定页序与标识、取得资源和管理持久化；SDK 接收已解码的旧页 JSON，经共享 C++ 转换为可编辑对象。SDK 不自动打开旧库，也不代表快照已写盘。应先检查已有新文档，只在全新隔离文档导入；失败或取消后丢弃暂存文档。宿主保存并验证快照和资源时还需自行处理原子发布、并发重试和不覆盖已有编辑。本轮未实现 Axis 对接。

当前根 CMake 选项 `AXIOM_ENABLE_NEARHUB_IMPORT` 默认开启，显式 `OFF` 关闭。关闭后不得调用这些接口；Web 可查询 `runtime.readBuildInfo().features.nearhubLegacyImport`。不能把内部测试桥或通用命令当作正式入口。

## 输入和预算

传入 UTF-8 JSON，根对象有 `version: 1` 和按旧源顺序排列的 `rows`。例如下面是合成的单页；空页使用 `{"version":1,"rows":[]}`：

```json
{"version":1,"rows":[{"status":1,"data":{"id":"sample-1","name":"displayGraphics","x":0,"y":0,"width":100,"height":40,"item":{"id":0},"bgColor":"{\"placeIndex\":11}","lineColor":"{\"placeIndex\":0}"}}]}
```

单次入口可传完整页；分批入口每次传上述完整包络，其中的 `rows` 可以包含任意数量的完整记录，无须由业务层按内部调度尺寸切分。批次保持源顺序、仅输入一次，SDK 内部分段并处理跨批引用、图层和擦除。`append` 完成后再提交下一批；失败、配额、取消后不得使用部分文档。

目前安全上限为每页累计源输入 128 MiB、100,000 行、500 万点，单条 JSON 记录 2 MiB；索引和临时存储另有配额。超限、格式错误及无法安全判定的同时间擦除会报错。4 MiB 以上的暂存数据按需溢写，原生使用私有临时文件，Web 使用 Worker 与 IndexedDB；Web 溢写还要求安全上下文、Web Locks 和 IndexedDB 能力。Android 建议使用 `AxiomAndroidSession.create(context, ...)` 以使用应用私有 cache。取消时清理暂存，异常退出后的 Web 孤儿库在后续导入时清理。真实内存包括调用方原始页、解析索引、Runtime、图形资源和快照，不等于暂存限额；C ABI 的一次性输入会在调用期间复制一次。较大的单条路径或对象的 Runtime 提交仍可能造成长帧，不能保证硬实时。

报告含 `converted`、`skipped` 和降级信息。无法恢复有效端点且无有效绑定的连接被跳过并列明原因；部分连线路由会降级为直线。擦除按旧时间顺序整笔命中，半径属于估算；图片/文件、部分几何、父子变换及资源依赖尚不完整，不能默认为无损。宿主应审阅报告并保存所需资源。

## Web / WASM

通过包根入口及配套版本的 WASM、Worker、planner 和字体资源使用，以下 `runtime` 是已创建并挂载的空文档：

```js
import { createRuntime } from '@mostorm/axiom';
const documentId = '00000000000000000000000000000001';
const runtime = await createRuntime({
  mount: document.querySelector('#board'),
  documentId,
  permission: 'localSingleUser',
});
const page = JSON.stringify({version: 1, rows: []});
const abort = new AbortController();
const report = await runtime.importLegacyJson(page, {
  signal: abort.signal,
  onProgress: progress => console.log(progress.phase, progress.processed),
});
// 以下 frontier 与 revision 是合成示例；实际应用使用宿主自己的有效元数据。
const checkpoint = {documentRevision: '1', recoveryFrontier: [8, 1, 16, 1, 24, 1]};
const snapshot = await runtime.captureSnapshot({generation: runtime.readState().generation, ...checkpoint});
const metadata = {...checkpoint, checkpointDigest: snapshot.checkpointDigest, resourceBinding: '1'};
// 宿主此时应保存 snapshot.bytes、metadata 和资源，再从持久化介质读回。
await runtime.close();
const reopened = await createRuntime({mount: document.querySelector('#board'), documentId,
  permission: 'localSingleUser', restore: {bytes: snapshot.bytes, metadata}});
console.log(reopened.readState().objects);
await reopened.close();
```

流式来源每批只读取一次，每个值均是完整 JSON 包络：

```js
const importer = await runtime.beginLegacyImport({onProgress: p => console.log(p)});
try {
  for await (const pageBatchJson of source) await importer.append(pageBatchJson);
  const report = await importer.finish();
  console.log(report.converted, report.skipped, report.degradations);
} catch (error) {
  await importer.cancel();
  throw error; // 丢弃暂存文档；取消或失败不等于持久化
}
```

`LegacyJson` 为字符串或 `Uint8Array`。`progress()` 返回阶段和可用计数，规划完成后可观察 `skipped`，`total` 可未知；`finish()` 完成 Runtime 提交，不负责宿主保存。保存可调用 `runtime.captureSnapshot({generation, documentRevision, recoveryFrontier})`，宿主保存返回的 `bytes` 和 `checkpointDigest` 等元数据，再以相同 `documentId` 和 `restore:{bytes,metadata}` 创建新 Runtime 验证。

## C ABI：Apple 和 Android

头文件为 `<axiom/native.h>`，链接 native SDK；所有 Session 操作在属主 UI 线程、非重入。调用方维持已附着视图及正常 `axiom_native_frame` 回调以推进提交。签名：

```c
int axiom_native_import_legacy_json(const char *session, uint32_t action,
  const uint8_t *json, size_t size, const char *font, size_t font_length,
  axiom_native_buffer *result);
int axiom_native_buffer_copy(axiom_native_buffer, void *destination,
  size_t capacity, size_t *required);
int axiom_native_buffer_release(axiom_native_buffer);
```

对于快照等含二进制结果的命令，优先使用同一公开头文件中的
`axiom_native_call_binary(session, json, length, input, inputSize, &responseJson, &responseBytes)`。
它返回独立的只读 JSON 和字节 buffer，不把数据展开成数字数组；无二进制结果时字节 handle 为零。
两个非零 handle 均须通过 `axiom_native_buffer_copy` 复制并调用 `axiom_native_buffer_release`，
可在会话关闭后从任意线程复制或释放；输入仍仅借用到属主线程调用返回。旧的 `axiom_native_call`
保留 JSON 数字数组行为。`ok`、可用快照、宿主写盘和发布仍是不同状态。

`ONCE` 接收一页，`BEGIN` 后对每个包络调用 `APPEND`，待 `PROGRESS` 的 `readyForInput` 为真再继续或 `FINISH`；等待 `phase == "completed"` 后读取报告。`PROGRESS` 和 `CANCEL` 不带输入。可选字体标识只在 `BEGIN` 或 `ONCE` 传入，必须是 32 位小写十六进制；无字体时传 `NULL, 0`。输入只借用到调用返回，返回状态为零仅表示传输成功，须读取 JSON 的 `ok`/`code`。例如，以下在已创建并附着的 `session` 上提交空页；宿主须在后续正常帧中查询进度：

```c
const char page[] = "{\"version\":1,\"rows\":[]}";
axiom_native_buffer out = 0;
int status = axiom_native_import_legacy_json(session, AXIOM_NATIVE_LEGACY_ONCE,
    (const uint8_t *)page, sizeof(page)-1, NULL, 0, &out);
if (status == AXIOM_NATIVE_OK) {
    size_t n = 0;
    axiom_native_buffer_copy(out, NULL, 0, &n);
    /* allocate n bytes, copy again, parse UTF-8 JSON and inspect ok/code */
    axiom_native_buffer_release(out);
}
/* On each subsequent owner-thread frame: axiom_native_frame(...), then
   call AXIOM_NATIVE_LEGACY_PROGRESS until completed or failed. */
```

`FRAGMENT_BEGIN`、`FRAGMENT_APPEND`、`FRAGMENT_END` 是可选的低级字节传输能力，不要求业务方使用。结果 buffer 可在会话关闭后存活，须调用对应 release。输入完整包络可超过内部片段尺寸，但仍受上述页和资源预算限制。

## Windows C / C++

Windows 公共头 `<axiom/api.h>` 提供 `axiom_import_legacy_json(axiom_runtime, uint32_t, const uint8_t *, size_t, const char *, size_t, axiom_buffer *)`；动作使用 `AXIOM_LEGACY_ONCE/BEGIN/APPEND/FINISH/PROGRESS/CANCEL`，buffer 使用 `axiom_buffer_copy`/`axiom_buffer_release`。`<axiom/axiom.hpp>` 的 `axiom::Runtime::importLegacyJson(LegacyImportAction, std::span<const uint8_t>, std::string_view)` 是调用方 C++ 封装，生命周期、线程和进度语义同 C。Windows x64 已使用锁定依赖编译并安装 DLL，公开 C/C++ 消费者已编译；SSH 的非交互会话因 D3D12 无法创建交换链而未完成画布导入和重载。Windows Native C 无视图消费者已实际验证公开导出、二进制 buffer 和未附着拒绝，不能代表有画布的完整流程；复现见 `verification/sdk_windows_dll/consumer/NEARHUB.md`。

## Android Kotlin

```kotlin
val session = AxiomAndroidSession.create(context)
// 将 session 附着到 AxiomCanvasView；保留 json 且在回调前不修改。
val importer = session.importLegacyJson(json = pageBytes, completion = { result ->
  result.onSuccess { report -> /* 宿主保存并重载快照 */ }
        .onFailure { error -> /* 丢弃暂存会话 */ }
}, onProgress = { progress -> /* 更新 UI */ })
// importer.cancel() 可取消
```

分批使用 `session.beginLegacyImport()`；每次 `append(bytes) { result -> ... }` 成功回调后再交下一批，最后 `finish { result -> ... }`。回调在主线程；每批 `ByteArray` 直到回调前必须保持存活且不变。公开 Kotlin 消费者已在隔离、离线的 Android 34 arm64 模拟器上使用合成样本验证导入、二进制快照与重开；实体设备尚未验证。

大快照可用 `val response = session.requestBinary(snapshotRequestJson)`，检查
`JSONObject(response.json).getBoolean("ok")` 后由宿主保存 `response.bytes` 及元数据。
它不把快照展开成 JSON 数组；返回的 `ByteArray` 为调用方所有。Windows C 的
`axiom_call` 本已有单独二进制 buffer，Web 的 `captureSnapshot` 返回 `Uint8Array`。
当前 React Native 通用请求桥仍使用数字数组，本项优化尚未覆盖 RN 快照传输。

## React Native

`NativeController` 从包根导出，先绑定正常的 `AxiomCanvasView`。它接受 `Uint8Array`；SDK 在内部拆分桥接并等待背压，直到 Promise 完成之前不能修改输入：

```ts
const abortController = new AbortController();
const report = await controller.importLegacyJson(pageBytes, {
  onProgress: p => console.log(p.phase), signal: abortController.signal,
});
// 原生读状态跨平台线程边界，必须 await。
const state = await controller.readState();
const frontier = [8, 1, 16, 1, 24, 1]; // 示例：实际值由宿主检查点提供
const snapshot = await controller.captureSnapshot({
  generation: state.generation, documentRevision: '1', recoveryFrontier: frontier,
});
const metadata = {documentRevision: '1', recoveryFrontier: frontier,
  checkpointDigest: snapshot.checkpointDigest, resourceBinding: '1'};
// 宿主需保存 snapshot.bytes、metadata 和关联资源，卸载画布后关闭原控制器。
await controller.close();
const restored = await createNativeController({documentId: state.documentId,
  permission: 'localSingleUser', restore: {bytes: snapshot.bytes, metadata}});
```

宿主将 `restored` 绑定到 `AxiomCanvasView`，完成挂载后读取状态：

```ts
const reloadedState = await restored.readState();
```

另一份已挂载的新文档可分批导入：

```ts
const importer = await anotherController.beginLegacyImport();
try {
  for await (const batchBytes of source) await importer.append(batchBytes);
  const secondReport = await importer.finish();
} catch (e) { await importer.cancel(); throw e; }
```

RN TypeScript 和 Codegen 已验证。Android 34 arm64 隔离模拟器已运行 Hermes 和 RN 0.83.10 bridgeless/Fabric，通过公开 JS 控制器、TurboModule 和真实画布验证一次导入、进度、快照重开、取消并在新文档重试及两批追加；这是实际 JS 到原生调用，不是旧架构 Bridge 或实体设备验收。可复现消费者见 `verification/sdk_react_native_live/`，另有原生模块直接调用和 JS mock 测试，各自不能代替其他平台设备验证。iOS 26.2 arm64 隔离模拟器也已通过同一真实 Hermes/Fabric JS 场景，包含一次导入、进度、快照重开、取消重试和两批追加。两端仅验证合成样本和模拟器，iOS 测试宿主使用空字体目录、没有覆盖字体渲染。Windows 隔离构建环境未找到 Node/npx，且缺少完整 RNW/C++/WinRT 方案配置，尝试编译未通过，不作为 RNW 构建成功。

## 验证范围与剩余工作

macOS 已安装包的原生 C/Metal 合成消费者和公开 Web 入口实跑前向绑定、擦除、重载和失败边界；Web 已覆盖超内部片段大小的单条记录、1,000 条有效图形一次输入与小批输入的重载像素一致、溢写、取消清理与重试。显式 OFF 的 macOS 安装包返回 `UNSUPPORTED`。用户私有三页也经 macOS 原生 C 和 Web 分别转换、快照重载和真实 Axiom 渲染；两种原生快照传输字节相同，平台图像只有极小像素舍入差异，没有写入真实产品库。16 份内置模板中中文 8 份和英文 7 份已通过公开入口导入、重载及引擎导出；英文第 4 份遇到同时间相交擦除而报告 `AMBIGUOUS_STROKE_ORDER`，未猜测顺序。iOS 隔离模拟器的公开 C/Metal 消费者已实跑 1,000 条一次输入、进度、取消重试和二进制快照重载；Android 34 arm64 隔离模拟器的混淆后公开 Kotlin 消费者也已验证这些场景。Windows 的交互画布导入、移动实体设备及 RN 的二进制快照传输仍需验证。以上均不证明全平台发布、Axis 持久化或所有旧元素无损；正式上线前需要各平台包消费者与设备回归、错误/取消/销毁竞态及性能验收。

一次 macOS 合成混合大页测试含 11,073 条记录和 15,923,256 字节输入，11071 条转换、2 条跳过，重载 11072 个对象。优化前采样发现新建根级矢量路径在依赖画布中反复触发全场景恢复；现对该特定插入使用增量投影，并保留连接依赖计算。直线、正交、曲线连线的完整投影等价及嵌套路径的保守回退测试通过。相同大页的提交从约 46.9 秒降至 17.3 秒，最长提交帧约从 443 毫秒降至 185 毫秒，但进程 RSS 高水位仍约 1,109 MB。

进一步用同样的 71 条复杂笔迹和连线、擦除分别配合 1,000 和 10,000 个图形测量；下表为单次本机结果，扫描计入输入后后台处理，提交不含扫描，单位为毫秒。两轮期间存在少量其他本机工作，不能当成严格性能承诺。

| 图形数 | 扫描 | 规划 | 提交 | 最终渲染 | 快照 | 重开 | 峰值 RSS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1,000 | 2,456 | 1.4 | 615 | 18.9 | 3,092 | 1,494 | 749 MB |
| 10,000 | 2,422 | 1.5 | 10,010 | 15.9 | 3,803 | 2,054 | 1,069 MB |

10,000 图形提交帧 P95 约 9.46 毫秒、最长约 170 毫秒。内存包含调用方输入、Runtime、渲染和快照，不是纯解析器内存；RSS 高水位差值不能精确等于导入额外瞬时内存。目前仍无法保证复杂大页硬性低延迟或端到端小内存。

同一 11,073 行样本的独立阶段 RSS（2 毫秒采样，十进制 MB）：输入峰值约 39，扫描约 75，提交峰值约 554、结束约 460，最终渲染约 461。旧原生 `axiom_native_call` 将约 9.24 MB 快照展开为 JSON 数字数组，SDK 阶段峰值约 1,076、调用方解码阶段约 1,122；改用 `axiom_native_call_binary` 后，提交峰值约 556、快照 SDK 阶段约 552、调用方复制阶段约 561、重开过程峰值约 597。调用方获取时间由约 771 毫秒降至 1.8 毫秒；两种方式均重载相同对象数，小样本的两种输出逐字节一致。RSS 为整个进程驻留内存，受分配器、采样间隔和测试负载影响；SDK 受控暂存预算不等于整个文档和快照的内存上限。

关闭临时移动模拟器后的同一 11,073 行大页复测：扫描约 2,153 毫秒、规划约 1.5 毫秒、提交约 11,244 毫秒、渲染约 7.8 毫秒、快照约 2,768 毫秒、重开约 2,027 毫秒；提交帧 P95 约 7.86 毫秒、最长约 172.32 毫秒，最长帧发生在转换提交阶段。2 毫秒采样的进程 RSS 峰值约 600 MB；仍会出现明显长帧，不能把后台解析与逐帧提交误认为硬实时。

另一次提交阶段采样显示 `createShape → IncrementalRuntimeCoordinator::apply → RuntimeScene::prepareIncremental → SharedVector<RuntimeSceneRecord>::write` 包含场景记录的写时复制，也看到场景同步；这解释了随场景增长仍存在重复投影成本，但采样不是对最长单帧的精确归因。消除此成本需要保持已发布场景快照隔离与连接线依赖语义，不能简单原地修改共享向量或跳过路由；本轮没有宣称解决长帧。
上述帧统计来自测试宿主连续调用 Runtime 帧推进，不是同时进行真实触摸/键鼠交互的 UI 响应测量；单个提交不能中途让出，最长帧会造成可见卡顿。输入生成和各列阶段之和约 18.4 秒，实际界面总耗时还取决于宿主、字体和设备。

本轮另定位到 11,073 行样本中最长约 172–180 毫秒帧发生在新建根级富文本的 `text.replace`，该操作原先触发全场景恢复；文字回执和当次连线路由服务的耗时很小。增量路径现支持有布局服务的根级富文本创建，并保留连线依赖、旧视图隔离和组内回退。同一合成页非探针复测最长提交帧约 33.47 毫秒，P95 约 8.13 毫秒；上轮分别为 172.32、7.86 毫秒。另一次跟踪中优化后最长帧对应连接线创建，约 39 毫秒；这是包含语义提交和场景更新的整个步骤，不代表纯路由耗时。单次提交总耗时受环境波动影响，不能据此宣称吞吐或全进程内存有保证。

更正：RN 公开的 `NativeController.readState()` 已正确声明为 `Promise<RuntimeState>`，原生 transport 也返回 Promise；此前误将内部 `ControlMethods` 的同步签名当成公开接口。包根导出的真实 TypeScript 消费者使用 `await` 通过严格类型检查，并在 Android Hermes/Fabric 模拟器中实跑导入与重载；此前 iOS 模拟器实跑的是使用相同公开接口的 JavaScript 消费者，当前 TypeScript 程序未在 iOS 复跑。本次只核对导入与重载涉及的状态读取，其他接口不因此自动获得额外验证。

同一 Release arm64 构建、同一混合页交替重复各六次后，提交阶段优化前中位数 17.74 秒（12.20–22.12 秒）、优化后 14.73 秒（12.63–20.16 秒）；提交帧 P95 中位数分别约 8.28 和 7.95 毫秒，最长帧中位数分别约 177.31 和 36.72 毫秒。进程 RSS 高水位中位数分别约 585.5 和 554.0 MB，包含应用输入、文档、场景和快照等，不能当作暂存预算。交替轮次中两次优化后较慢，机器还有其他活动负载、结果范围重叠，因此没有确认持续吞吐退化，也不能排除较小差异。上述帧数据来自连续驱动的测试宿主，不能代表真实交互的响应时间或硬实时保证。
