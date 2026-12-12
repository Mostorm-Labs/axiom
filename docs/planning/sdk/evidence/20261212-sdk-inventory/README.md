# Axiom SDK 接口清单

2026-12-12 · [codex/windows-ink-options 1d0cd20e8](https://github.com/Mostorm-Labs/axiom/tree/1d0cd20e8952804717aa3d2a40c1053d141569b2) · 对照 [main / v2.0.0](https://github.com/Mostorm-Labs/axiom/tree/a6e0714a73983686e2e74937983ebce0b8f5fe1f)

[离线检索页](Axiom-SDK.html) 可在下载后用浏览器打开，展开行查看签名或导出筛选结果。另附[完整 CSV](Axiom-SDK.csv)。本清单记录分支在上述提交的接口，分支新增项不代表已发布。

Web 和 RN 共享 **141 个实例方法**，按完整调用路径去重。平台扩展、Demo 和宿主工具另列。各语言绑定是同一套能力的不同入口，不能相加当作功能总量。

| 范围 | 数量 | 说明 |
|---|---:|---|
| 共享产品方法 | 139 | 编辑、渲染、资源、快照、同步和能力查询等 |
| 共享公开诊断方法 | 2 | diagnostics.readCacheProfile 与 diagnostics.readCacheUsage |
| Web 工厂 / 锚点 | 3 / 8 | createRuntime、createController、createAnchorLayer，另有独立 AnchorLayer 实例 |
| RN 入口 | 1 个工厂 + 1 个组件 | createNativeController 与 AxiomCanvasView |
| RN 加速扩展 | 2 + 2 | 当前功能分支新增，RNW 和 Android 各有 read、configure |
| 跨平台 Native C | 13 + 2 | 13 个共用入口，另 2 个仅 Android |
| Windows C | 16 | 当前 Windows 原生包的 DLL 同时导出 13 个 Native C 入口，共 29 个 |
| Windows C++ | 144 | axiom::Runtime 的公开普通成员方法，调用方编译。构造、析构和辅助类型另列 |

## 笔迹加速的产品与调试边界

**产品只加速圆头笔，预览跟随当前笔刷。** 圆头笔包括定宽 `round-regular` 与压力 `round-handdrawn` 两个预设。加速层按当前颜色、有效不透明度和笔宽绘制临时预览，最终笔迹、压力曲线、材质和撤销仍由 Runtime 处理。

| 参数 | 产品接入 | 调试对照 |
|---|---|---|
| `enabled` | RNW 默认开启。兼容的朗国 S65 需显式启用 | 开关加速，对比常规绘制 |
| `brushMode` | `round`，仅圆头笔 | `allInk`，其他持久笔刷使用简化预览，激光笔除外 |
| `color`、`opacity` | 两项都为 `brush` | 可分别指定 `#RRGGBB` 和 0–1 |
| `showDelayMs` | 0，落笔即显示 | 0–250 毫秒 |
| `hideAfter`、`hideDelayMs` | `presented`，正式画面接手后不额外停留 | 可改为 `lift`，从抬笔起计时，或额外停留 0–250 毫秒 |

以上是用法与默认值的区分。两端分别使用 `windowsInkPreview` 和 `androidInkPreview`。调试面板调用同一平台的公开 `configure()` 方法，SDK 没有按构建类型禁止覆盖。部分更新保留未传字段，重新打开开关不会清空自定义值。产品不应复用带有调试覆盖的会话。

**Windows 传统 DLL 子窗口有兼容默认值。** 单独打开 `windowsBoardInkPreview` 会使用蓝色 `#006eff`、不透明度 0.5。要跟随笔刷，在 `open_json` 中同时传入以下设置。RNW 原生绑定已默认跟随笔刷。

```json
{
  "windowsBoardInkPreview": true,
  "windowsInkPreview": {
    "brushMode": "round",
    "color": "brush",
    "opacity": "brush",
    "showDelayMs": 0,
    "hideAfter": "presented",
    "hideDelayMs": 0
  }
}
```

独立 Win32 试写工具的蓝色预设用于看清交接。可用「SDK 默认」恢复圆头笔跟随模式。

## 最容易混淆的接口

- **公开诊断**。创建时可传 `diagnostics.cacheProfile`，省略采用平台策略。没有 `setCacheProfile()`。查询走 `diagnostics.readCacheProfile()` 和 `diagnostics.readCacheUsage()`。详见[缓存契约](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/docs/planning/sdk/diagnostic-cache-profiles.md)。
- **产品数据**。快照、资源、回放、远端操作和数据移交都是产品接口。保存使用 `captureSnapshot()` 配合资源数据与操作日志，恢复通过工厂的 `documentId` 和 `restore`。SDK 提交、本地落盘和云端确认分别处理。
- **Demo 文件**。`.axiom-debug` 整合快照、资源和相机，格式由 Demo 维护。RN 导入和导出取决于文件适配器。文件不携带渲染缓存，在接收设备按本地配置重建。Demo 换档通过创建新会话再恢复内容完成，撤销历史重新开始。
- **Demo 参数**。笔宽、颜色、激光笔拖尾、手绘程度由产品 SDK 支持。标准、手绘、暖色等预设搭配由产品壳决定。RNW 渲染分辨率命令 `windowsCanvasResolution` 是私有 Demo 通道。
- **能力读取**。`readBuildInfo()` 是产品方法，可用于启用功能与兼容判断，也可显示在诊断面板。检查 `features.diagnosticCacheProfiles` 与 `features.diagnosticCacheUsage` 后再读缓存信息。

## 调用约定

Web 根包为 `@mostorm/axiom`，RN 根包为 `@mostorm/axiom-react-native`，入口 `./demo` 用于示例。共享 Controller 的状态查询返回 Promise。两个订阅方法同步返回取消订阅函数。Web 的 Runtime 还暴露 canvas，读取多为同步。SDK_VERSION、SDK_SEMVER、SDK_BUILD_NUMBER 和 version 属于值。sessionToken 是不透明标识。

可用缓存档位为 low、medium、high、higher、extreme、maximum、ultra、unlimited。最后一档放开指定缓存预算，仍受进程、GPU 及系统内存限制。readCacheUsage 返回 canonicalBytes 和 previewBytes 两个字节数字符串。

Windows 通过 axiom_call 或 axiom_native_call 传递 JSON 命令。检查 C 状态码后仍需检查回复中的 ok 和 code。C++ 用 invoke 传递同一命令。下例是诊断查询，属于命令载荷，不额外增加 C 函数。

```json
{"command":"diagnostics","action":"readCacheUsage"}
```

## 核对范围

- 在 Chrome 中加载配套 Web/WASM，核对 Runtime、Controller、AnchorLayer 的方法名和两项诊断读数。核对 RN 共享传输层的方法名、Windows DLL 和 Apple 框架导出。Android 专用入口按声明与实现核对。没有逐项实测全部设备与行为。
- 函数名称链接至该提交的 SDK 声明或实现。Demo 与宿主部分列出与此次审查相关的辅助项。此快照不改变 SDK 契约或兼容性要求。

## 共享实例（141 项）

### 会话、事件与能力（6）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`readBuildInfo`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L106) | 产品接口 | Web · RN | 读取 SDK 版本、构建信息、平台和能力位。可用于产品兼容判断。 |
| [`readState`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L107) | 产品接口 | Web · RN | 读取文档、相机、选中对象、工具和撤销重做状态。 |
| [`subscribeState`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L113) | 产品接口 | Web · RN | 订阅画板状态变化，返回取消订阅函数。 |
| [`subscribeOperations`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L112) | 产品接口 | Web · RN | 订阅操作包，交给外部数据层持有和落盘。 |
| [`dispatchEvents`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L114) | 产品接口 | Web · RN | 派发待处理的状态与操作事件。 |
| [`close`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L170) | 产品接口 | Web · RN | 请求结束会话，关闭前先处理尚未移交的数据。 |

### 绘制工具与笔刷（8）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`selectTool`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L124) | 产品接口 | Web · RN | 切换书写、选择、橡皮擦、平移或文字工具。 |
| [`selectShape`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L125) | 产品接口 | Web · RN | 选择下一次创建的图形、连线、便签、表格或分区。 |
| [`setInk`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L127) | 产品接口 | Web · RN | 设置笔宽、不透明度和颜色。 |
| [`setEraser`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L128) | 产品接口 | Web · RN | 切换整对象擦除或局部擦除，设置直径。 |
| [`brushPresets`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L129) | 产品接口 | Web · RN | 列出当前引擎支持的笔刷标识和修订号。 |
| [`selectBrush`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L129) | 产品接口 | Web · RN | 按笔刷标识和修订号选择笔刷。 |
| [`readBrushConfig`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L130) | 产品接口 | Web · RN | 读取当前笔刷的完整配置。 |
| [`setBrushConfig`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L130) | 产品接口 | Web · RN | 更新笔刷参数。压力、平滑、材质、激光笔拖尾和消隐参数均走此入口。 |

### 画板、视口与历史（11）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`readBackground`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L108) | 产品接口 | Web · RN | 读取画板背景模式、底色和图案颜色。 |
| [`setBackground`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L111) | 产品接口 | Web · RN | 修改文档背景，包含点阵、网格、羊皮纸和笔记本等模式。 |
| [`readBoardOverview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L139) | 产品接口 | Web · RN | 读取已提交内容范围和分区摘要，可供缩略图使用。 |
| [`panBy`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L133) | 产品接口 | Web · RN | 按给定偏移量平移视口。 |
| [`zoomAt`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L133) | 产品接口 | Web · RN | 围绕指定位置缩放到目标倍率。 |
| [`fitContent`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L134) | 产品接口 | Web · RN | 将全部内容适配到视口。 |
| [`fitSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L134) | 产品接口 | Web · RN | 将选中内容适配到视口。 |
| [`fitObject`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L134) | 产品接口 | Web · RN | 将指定对象适配到视口。 |
| [`undo`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L133) | 产品接口 | Web · RN | 撤销一次本地编辑。 |
| [`redo`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L133) | 产品接口 | Web · RN | 重做一次已撤销的编辑。 |
| [`exportImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L110) | 产品接口 | Web · RN | 将已提交内容导出为 PNG 或 JPEG 图片，支持 jpg 与 jpeg。 |

### 选择与对象操作（13）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`readSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L123) | 产品接口 | Web · RN | 读取选中根对象、边界、变换、可用动作和版本。 |
| [`setSelectionMode`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L126) | 产品接口 | Web · RN | 切换点选、框选或套索选择。 |
| [`resizeSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L135) | 产品接口 | Web · RN | 修改选中对象尺寸。 |
| [`transformSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L135) | 产品接口 | Web · RN | 对选区应用仿射变换。 |
| [`orderSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L132) | 产品接口 | Web · RN | 将选中内容置顶或置底。 |
| [`lockSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L136) | 产品接口 | Web · RN | 设置选中对象的锁定状态。 |
| [`unlockSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L136) | 产品接口 | Web · RN | 解锁选中对象。 |
| [`setSelectionVisible`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L136) | 产品接口 | Web · RN | 设置选中对象可见性。 |
| [`deleteSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L136) | 产品接口 | Web · RN | 删除选中对象。 |
| [`copySelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L119) | 产品接口 | Web · RN | 生成对象剪贴板数据和来源版本戳。 |
| [`cutSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L120) | 产品接口 | Web · RN | 校验复制时获得的版本戳后剪切。 |
| [`duplicateSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L121) | 产品接口 | Web · RN | 复制选中对象并可指定偏移。 |
| [`pasteObjects`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L122) | 产品接口 | Web · RN | 粘贴序列化对象数据并可指定偏移。 |

### 外观与预览（9）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`setAppearance`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L131) | 产品接口 | Web · RN | 修改基础填充、边框、线宽与透明度，可指定作用于当前选择。 |
| [`appearance.read`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L75) | 产品接口 | Web · RN | 读取选中对象外观、可修改范围、混合状态和版本戳。 |
| [`appearance.readDefaults`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L75) | 产品接口 | Web · RN | 读取后续新建对象的外观默认值。 |
| [`appearance.setDefaults`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L77) | 产品接口 | Web · RN | 更新后续新建对象的外观，不修改已有对象。 |
| [`appearance.patch`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L76) | 产品接口 | Web · RN | 一次性更新选中对象的手绘、排线、圆角、描边等外观。 |
| [`appearance.begin`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L78) | 产品接口 | Web · RN | 开始外观编辑会话，获取编辑令牌。 |
| [`appearance.updatePreview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L79) | 产品接口 | Web · RN | 更新瞬态外观预览，不产生文档操作。 |
| [`appearance.commit`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L80) | 产品接口 | Web · RN | 一次提交预览的修改，无变化时不产生新操作。 |
| [`appearance.cancel`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L80) | 产品接口 | Web · RN | 取消编辑并移除临时外观。 |

### 多选与权限（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`multi.read`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L151) | 产品接口 | Web · RN | 读取多选属性、混合值、适用范围和排除原因。 |
| [`multi.readValues`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L151) | 产品接口 | Web · RN | 按属性号和版本戳查询适用对象的值。 |
| [`multi.setPermission`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L151) | 产品接口 | Web · RN | 设置宿主提供的编辑权限上下文。 |
| [`multi.setProperty`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L151) | 产品接口 | Web · RN | 校验适用列表和版本戳后批量改属性。 |
| [`multi.setStrokeWidth`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L151) | 产品接口 | Web · RN | 批量设置选中对象的线宽。 |

### 连线、便签与路径（10）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`createConnector`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L159) | 产品接口 | Web · RN | 创建直线、曲线或折线，支持对象附着和端点装饰。 |
| [`readConnector`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L164) | 产品接口 | Web · RN | 读取端点、路径、路由状态及端点编辑结果。 |
| [`readConnectorDefaults`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L160) | 产品接口 | Web · RN | 读取新建连线默认路径和端点参数。 |
| [`setConnectorEndpoint`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L161) | 产品接口 | Web · RN | 更新一端的位置或附着对象。 |
| [`setConnectorDecoration`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L162) | 产品接口 | Web · RN | 设置起终点装饰，可作用于默认值或目标对象。 |
| [`setConnectorRouting`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L163) | 产品接口 | Web · RN | 设置直线、曲线、折线与弯曲量。 |
| [`createSticky`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L165) | 产品接口 | Web · RN | 创建便签并返回对象 ID。 |
| [`readSelectedSticky`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L165) | 产品接口 | Web · RN | 读取当前便签的尺寸等信息。 |
| [`createVectorPath`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L100) | 产品接口 | Web · RN | 从路径命令和填充规则创建矢量路径。 |
| [`readVectorPath`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L101) | 产品接口 | Web · RN | 读取路径命令、变换、填充规则和外观。 |

### 表格（15）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`table.create`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L85) | 产品接口 | Web · RN | 按行列数和位置创建表格。 |
| [`table.read`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L87) | 产品接口 | Web · RN | 读取表格结构、当前单元格、文字和网格样式。 |
| [`table.select`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L87) | 产品接口 | Web · RN | 选择指定单元格。 |
| [`table.edit`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L87) | 产品接口 | Web · RN | 进入单元格的文本编辑会话。 |
| [`table.navigate`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L86) | 产品接口 | Web · RN | 在单元格之间向前或向后移动。 |
| [`table.insertRow`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L88) | 产品接口 | Web · RN | 在指定位置插入一行。 |
| [`table.insertColumn`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L88) | 产品接口 | Web · RN | 在指定位置插入一列。 |
| [`table.removeRow`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L89) | 产品接口 | Web · RN | 删除指定行。 |
| [`table.removeColumn`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L89) | 产品接口 | Web · RN | 删除指定列。 |
| [`table.setRowHeight`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L90) | 产品接口 | Web · RN | 设置指定行高度。 |
| [`table.setColumnWidth`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L90) | 产品接口 | Web · RN | 设置指定列宽度。 |
| [`table.setCellStyle`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L91) | 产品接口 | Web · RN | 设置单元格的填充和文字样式。 |
| [`table.setGridStyle`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L92) | 产品接口 | Web · RN | 修改网格线颜色和宽度。 |
| [`table.setFill`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L93) | 产品接口 | Web · RN | 修改整张表格的填充色。 |
| [`table.clearContent`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L94) | 产品接口 | Web · RN | 清空表格内容，保留表格结构。 |

### 文字、字体与输入法（24）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`text.read`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L143) | 产品接口 | Web · RN | 读取文本编辑、选区、输入法和格式快照。 |
| [`text.fonts`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L143) | 产品接口 | Web · RN | 读取字体资源目录。 |
| [`text.fontStatus`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L143) | 产品接口 | Web · RN | 查询指定字体的加载状态。 |
| [`text.importFont`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L144) | 产品接口 | Web · RN | 导入字体字节，可指定回退字体。 |
| [`text.readCreationDefaults`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L145) | 产品接口 | Web · RN | 读取新建文字和首次添加标签的字体、颜色默认值。 |
| [`text.setCreationDefaults`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L145) | 产品接口 | Web · RN | 设置文字创建默认值。 |
| [`text.create`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L146) | 产品接口 | Web · RN | 在指定位置创建文字。 |
| [`text.edit`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L146) | 产品接口 | Web · RN | 进入指定对象的文字编辑。 |
| [`text.editAtPoint`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L146) | 产品接口 | Web · RN | 从画布位置进入文字编辑。 |
| [`text.replace`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L147) | 产品接口 | Web · RN | 替换文本或指定范围内的内容。 |
| [`text.select`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L147) | 产品接口 | Web · RN | 设置文本选择范围。 |
| [`text.selectAll`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L148) | 产品接口 | Web · RN | 全选当前编辑的文字。 |
| [`text.backspace`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L148) | 产品接口 | Web · RN | 执行退格删除。 |
| [`text.delete`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L148) | 产品接口 | Web · RN | 执行向前删除。 |
| [`text.moveLeft`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L148) | 产品接口 | Web · RN | 将插入点向左移动。 |
| [`text.moveRight`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L148) | 产品接口 | Web · RN | 将插入点向右移动。 |
| [`text.escape`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L149) | 产品接口 | Web · RN | 向文本会话发送退出意图。 |
| [`text.insertParagraph`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L149) | 产品接口 | Web · RN | 插入新段落。 |
| [`text.setWidth`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L149) | 产品接口 | Web · RN | 修改文字布局宽度。 |
| [`text.resync`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L149) | 产品接口 | Web · RN | 重新同步文本编辑投影。 |
| [`text.retry`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L149) | 产品接口 | Web · RN | 重试待处理的文本编辑。 |
| [`text.format`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L150) | 产品接口 | Web · RN | 应用字体、字号、颜色、对齐和装饰等格式。 |
| [`text.finish`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L150) | 产品接口 | Web · RN | 尝试结束编辑并返回是否已完成。 |
| [`text.completeComposition`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L150) | 产品接口 | Web · RN | 尝试结束输入法组合并报告结果。 |

### 图片与裁剪（9）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`importImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L153) | 产品接口 | Web · RN | 导入 PNG、JPEG 或 WebP 图片。 |
| [`replaceImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L154) | 产品接口 | Web · RN | 替换目标图片，可携带完整目标版本。 |
| [`readSelectedImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L155) | 产品接口 | Web · RN | 读取当前图片和可编辑状态。 |
| [`resizeImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L156) | 产品接口 | Web · RN | 调整图片尺寸，可指定自由拉伸。 |
| [`readCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L155) | 产品接口 | Web · RN | 读取裁剪会话和当前区域。 |
| [`beginCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L157) | 产品接口 | Web · RN | 开始裁剪，返回会话令牌。 |
| [`updateCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L157) | 产品接口 | Web · RN | 预览新的裁剪区域、尺寸与倍率。 |
| [`commitCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L158) | 产品接口 | Web · RN | 提交当前裁剪。 |
| [`cancelCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L158) | 产品接口 | Web · RN | 退出并取消裁剪。 |

### 分区与组合（14）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`createSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L137) | 产品接口 | Web · RN | 创建分区。 |
| [`wrapInSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L137) | 产品接口 | Web · RN | 将对象包入分区。 |
| [`releaseSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L137) | 产品接口 | Web · RN | 解除分区。 |
| [`reparent`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L137) | 产品接口 | Web · RN | 更改对象的父级。 |
| [`resizeSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L137) | 产品接口 | Web · RN | 调整分区边界。 |
| [`renameSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L137) | 产品接口 | Web · RN | 更新分区标题。 |
| [`setSectionTitleEditor`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L138) | 产品接口 | Web · RN | 设置标题的画布内、面板或关闭编辑状态。 |
| [`readSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L140) | 产品接口 | Web · RN | 查询分区边界、成员与标题布局。 |
| [`selectSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L141) | 产品接口 | Web · RN | 选择指定分区。 |
| [`selectSectionChildren`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L141) | 产品接口 | Web · RN | 选择指定分区的子对象。 |
| [`group`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L142) | 产品接口 | Web · RN | 组合选中的对象。 |
| [`ungroup`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L142) | 产品接口 | Web · RN | 解散组合。 |
| [`enterGroup`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L142) | 产品接口 | Web · RN | 进入组内编辑。 |
| [`leaveGroup`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L142) | 产品接口 | Web · RN | 离开组内编辑。 |

### 快照、回放与协作（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`captureSnapshot`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L166) | 产品接口 | Web · RN | 导出正式文档快照、检查点摘要和提交边界。恢复经创建参数 restore。 |
| [`applyReplayOperation`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L168) | 产品接口 | Web · RN | 回放一条历史操作。 |
| [`applyReplayOperations`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L169) | 产品接口 | Web · RN | 批量回放历史操作并读取逐条结果。 |
| [`applyRemoteOperation`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L170) | 产品接口 | Web · RN | 应用一条远端操作。 |
| [`applyRemoteOperations`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L167) | 产品接口 | Web · RN | 批量应用远端操作并读取逐条结果。 |

### 数据移交与保存状态（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`data.attach`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L115) | 产品接口 | Web · RN | 接入外部数据层的操作队列，配置容量。 |
| [`data.status`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L115) | 产品接口 | Web · RN | 读取操作积压和移交状态。 |
| [`data.readNext`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L116) | 产品接口 | Web · RN | 按游标读取下一条操作包。 |
| [`data.release`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L117) | 产品接口 | Web · RN | 确认外部已接管的操作范围并释放队列占用。 |
| [`data.reportStatus`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L118) | 产品接口 | Web · RN | 回报本地持久化和云同步进度，二者分别记录。 |

### 资源管理（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`resources.list`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L152) | 产品接口 | Web · RN | 获取资源目录、修订和绑定信息。 |
| [`resources.token`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L152) | 产品接口 | Web · RN | 取得当前资源令牌。 |
| [`resources.receipt`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L152) | 产品接口 | Web · RN | 查询资源提交或交付的回执。 |
| [`resources.readBytes`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L152) | 产品接口 | Web · RN | 读取已绑定资源的字节。 |
| [`resources.publish`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L152) | 产品接口 | Web · RN | 用匹配的资源令牌提交资源字节。 |

### 缓存诊断（2）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`diagnostics.readCacheProfile`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L105) | 公开诊断 | Web · RN | 查询当前档位、支持档位和每个渲染器的缓存预算。未显式选择时可能为 default。 |
| [`diagnostics.readCacheUsage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L105) | 公开诊断 | Web · RN | 读取正式层和预览层已计入缓存预算的字节数字符串。统计范围不含整个进程或所有显存。 |

## 入口与组件（14 项）

### 创建实例（4）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`createController`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L116) | 产品接口 | Web | 创建 Web 异步 Controller，适合与 RN 共用控制逻辑。 |
| [`createRuntime`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L115) | 产品接口 | Web | 创建 Web Runtime。保留 canvas、同步查询和浏览器宿主选项。 |
| [`createAnchorLayer`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L20) | 产品接口 | Web | 为同一 SDK 创建的 Web Runtime 建立 DOM 锚点图层。 |
| [`createNativeController`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/controller.ts#L82) | 产品接口 | RN | 创建原生 Controller，使用 sessionToken 绑定 AxiomCanvasView。 |

### 原生视图（1）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`AxiomCanvasView`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/index.ts#L11) | 产品接口 | RN | 将原生 Controller 的不透明会话令牌绑定到平台视图。 |

### C++ 构造与工具（8）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`axiom::Runtime`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L107) | 产品接口 | Windows | 使用 Windows 选项创建客户端包装对象。 |
| [`axiom::~Runtime`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L126) | 产品接口 | Windows | 销毁客户端包装对象。建议先正常 close。 |
| [`axiom::Buffer::Buffer`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L32) | 产品接口 | Windows | 接管 SDK 输出缓冲区句柄。 |
| [`axiom::Buffer::~Buffer`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L33) | 产品接口 | Windows | 释放 SDK 缓冲区。 |
| [`axiom::Buffer::bytes`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L39) | 产品接口 | Windows | 复制缓冲区字节。 |
| [`axiom::Buffer::text`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L48) | 产品接口 | Windows | 复制 UTF-8 文本。 |
| [`axiom::check`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L24) | 产品接口 | Windows | 检查 C 状态码并在失败时抛出客户端异常。 |
| [`axiom::Error`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L21) | 产品接口 | Windows | 构造 Windows 客户端错误。 |

### 错误处理（1）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`AxiomError`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L4) | 产品接口 | Web · RN | 公共错误类型，读取 code 和 details。 |

## Web 锚点（8 项）

### DOM 锚点（8）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`AnchorLayer.create`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L9) | 产品接口 | Web | 以世界坐标矩形创建锚点。 |
| [`AnchorLayer.get`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L10) | 产品接口 | Web | 按 ID 读取锚点。 |
| [`AnchorLayer.getElement`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L12) | 产品接口 | Web | 借用锚点的 DOM 容器，用于放置宿主内容。 |
| [`AnchorLayer.list`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L13) | 产品接口 | Web | 列出该图层的锚点。 |
| [`AnchorLayer.setRect`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L14) | 产品接口 | Web | 更新锚点的位置与尺寸。 |
| [`AnchorLayer.readTransform`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L16) | 产品接口 | Web | 读取世界坐标到逻辑像素的变换。 |
| [`AnchorLayer.remove`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L17) | 产品接口 | Web | 移除指定锚点。 |
| [`AnchorLayer.dispose`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/axiom.d.mts#L18) | 产品接口 | Web | 销毁锚点图层。 |

## RN 平台扩展（4 项）

### 笔迹加速（4）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`androidInkPreview.read`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/controller.ts#L29) | 平台扩展 · 分支新增 | RN Android | 读取加速层状态和当前设置，核对圆头笔范围、笔刷跟随和交接时机。 |
| [`androidInkPreview.configure`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/controller.ts#L30) | 平台扩展 · 分支新增 | RN Android | 调整笔迹加速。产品只用圆头笔并跟随笔刷，调试可单独设置笔型范围、颜色、不透明度和时机。 |
| [`windowsInkPreview.read`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/controller.ts#L29) | 平台扩展 · 分支新增 | RNW | 读取加速层状态和当前设置，核对圆头笔范围、笔刷跟随和交接时机。 |
| [`windowsInkPreview.configure`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/controller.ts#L30) | 平台扩展 · 分支新增 | RNW | 调整笔迹加速。产品只用圆头笔并跟随笔刷，调试可单独设置笔型范围、颜色、不透明度和时机。 |

## Native C（15 项）

### C ABI 与宿主（10）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`axiom_native_initialize`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L47) | 产品接口 | Apple · Android · Windows | 在宿主 UI 线程初始化库并提供资源根路径。 |
| [`axiom_native_create`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L51) | 产品接口 | Apple · Android · Windows | 创建会话，可携带快照，返回字符串令牌。 |
| [`axiom_native_attach`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L52) | 产品接口 | Apple · Android · Windows | 绑定宿主视图与渲染表面，返回本次挂载代次。 |
| [`axiom_native_detach`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L53) | 产品接口 | Apple · Android · Windows | 按代次解绑表面，保留会话。 |
| [`axiom_native_resize`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L54) | 产品接口 | Apple · Android · Windows | 更新逻辑尺寸和设备像素比。 |
| [`axiom_native_frame`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L55) | 产品接口 | Apple · Android · Windows | 提供一次原生帧调度机会。 |
| [`axiom_native_call`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L86) | 产品接口 | Apple · Android · Windows | 提交会话 JSON 命令，产品与诊断共用。检查返回状态和回执中的 ok、code。 |
| [`axiom_native_close`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L87) | 产品接口 | Apple · Android · Windows | 关闭会话。 |
| [`axiom_native_buffer_copy`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L88) | 产品接口 | Apple · Android · Windows | 查询长度或复制原生回复字节。 |
| [`axiom_native_buffer_release`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L89) | 产品接口 | Apple · Android · Windows | 释放原生回复缓冲区。 |

### 平台输入（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`axiom_native_input`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L56) | 产品接口 | Apple · Android · Windows | 提交带代次的原生指针样本。 |
| [`axiom_native_android_ink_input`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L68) | 平台扩展 · 分支新增 | Android | Android 可选输入通道，提交同一批样本并返回预览判定与样式。避免再用普通输入重复提交。 |
| [`axiom_native_android_ink_frame`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L72) | 平台扩展 · 分支新增 | Android | Android 可选帧通道，反馈常规渲染已提交的代次。不能证明物理屏幕已经显示。 |
| [`axiom_native_hover`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L78) | 产品接口 | Apple · Android · Windows | 上报宿主悬停位置或离开事件。 |
| [`axiom_native_navigation`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/include/axiom/native.h#L82) | 产品接口 | Apple · Android · Windows | 提交宿主平移或缩放手势。 |

## Windows C（16 项）

### C ABI 与宿主（12）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`axiom_abi_version`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L62) | 产品接口 | Windows | 查询 Windows C ABI 版本。 |
| [`axiom_create`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L63) | 产品接口 | Windows | 按配置创建 Windows Runtime，返回不透明句柄及错误缓冲区。 |
| [`axiom_call`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L64) | 产品接口 | Windows | 提交 JSON 命令及可选字节。产品和诊断共用此入口，须解析业务回执。 |
| [`axiom_window`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L66) | 产品接口 | Windows | 取得 SDK 创建的借用 HWND，交由宿主定位。 |
| [`axiom_close`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L67) | 产品接口 | Windows | 有序关闭，遇到 BUSY 时等待并重试。 |
| [`axiom_abandon`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L69) | 产品接口 | Windows | 强制结束，不能据此承诺保存完成。 |
| [`axiom_subscribe`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L70) | 产品接口 | Windows | 按事件掩码订阅状态或操作，返回订阅令牌。 |
| [`axiom_unsubscribe`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L72) | 产品接口 | Windows | 按令牌取消订阅。 |
| [`axiom_dispatch_events`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L73) | 产品接口 | Windows | 在所有者线程显式派发事件。 |
| [`axiom_buffer_size`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L74) | 产品接口 | Windows | 查询 SDK 输出缓冲区长度。 |
| [`axiom_buffer_copy`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L75) | 产品接口 | Windows | 将输出缓冲区复制到调用方内存。 |
| [`axiom_buffer_release`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L76) | 产品接口 | Windows | 释放 SDK 输出缓冲区。 |

### 平台输入（4）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`axiom_input_source`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L88) | 产品接口 | Windows | 注册或移除外部输入源。 |
| [`axiom_input_begin`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L89) | 产品接口 | Windows | 开始外部输入接触，获取接触身份。 |
| [`axiom_input_submit`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L90) | 产品接口 | Windows | 提交同一接触的输入样本。 |
| [`axiom_input_cancel`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/api.h#L91) | 产品接口 | Windows | 取消指定接触。 |

## Windows C++（144 项）

### Windows 调用封装（42）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::handle`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L132) | 产品接口 | Windows | 取得不透明 Runtime 句柄。 |
| [`Runtime::window`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L135) | 产品接口 | Windows | 读取借用的宿主窗口句柄。 |
| [`Runtime::invoke`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L140) | 产品接口 | Windows | 调用 JSON 命令，返回 JSON 与二进制结果。也可调用 diagnostics。 |
| [`Runtime::abandon`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L163) | 产品接口 | Windows | 强制结束，不保证保存或完成输入法操作。 |
| [`Runtime::frame`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L172) | 产品接口 | Windows | 提交帧调度请求。 |
| [`Runtime::subscribe`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L177) | 产品接口 | Windows | 按掩码订阅事件。 |
| [`Runtime::unsubscribe`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L191) | 产品接口 | Windows | 取消事件订阅。 |
| [`Runtime::resize`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L223) | 产品接口 | Windows | 更新表面尺寸与像素比。 |
| [`Runtime::loseSurface`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L226) | 产品接口 | Windows | 报告渲染表面丢失。 |
| [`Runtime::control`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L229) | 产品接口 | Windows | 通过 kind 发送受支持的编辑控制命令。 |
| [`Runtime::ink`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L233) | 产品接口 | Windows | 进入书写。 |
| [`Runtime::select`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L236) | 产品接口 | Windows | 进入选择。 |
| [`Runtime::erase`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L239) | 产品接口 | Windows | 进入擦除。 |
| [`Runtime::text`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L242) | 产品接口 | Windows | 进入文字工具。 |
| [`Runtime::rectangle`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L245) | 产品接口 | Windows | 进入矩形创建。 |
| [`Runtime::ellipse`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L248) | 产品接口 | Windows | 进入椭圆创建。 |
| [`Runtime::triangle`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L251) | 产品接口 | Windows | 进入三角形创建。 |
| [`Runtime::sticky`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L254) | 产品接口 | Windows | 进入便签创建。 |
| [`Runtime::tableTool`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L257) | 产品接口 | Windows | 进入表格创建。 |
| [`Runtime::sectionTool`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L258) | 产品接口 | Windows | 进入分区创建。 |
| [`Runtime::line`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L259) | 产品接口 | Windows | 进入直线创建。 |
| [`Runtime::arrow`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L262) | 产品接口 | Windows | 进入箭头创建。 |
| [`Runtime::hand`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L288) | 产品接口 | Windows | 进入平移。 |
| [`Runtime::objectEraser`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L291) | 产品接口 | Windows | 进入对象擦除。 |
| [`Runtime::partialEraser`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L295) | 产品接口 | Windows | 进入局部擦除。 |
| [`Runtime::readWindowsInkPreview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L304) | 平台扩展 · 分支新增 | Windows | 读取已启用 Windows Ink 宿主的预览参数及可用状态。 |
| [`Runtime::configureWindowsInkPreview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L307) | 平台扩展 · 分支新增 | Windows | 局部更新 Windows Ink 参数，书写和交接过程中可能返回 BUSY。 |
| [`Runtime::section`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L359) | 产品接口 | Windows | 发送分区或分组操作。 |
| [`Runtime::connector`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L424) | 产品接口 | Windows | 发送连线操作。 |
| [`Runtime::appearanceCommand`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L441) | 产品接口 | Windows | 发送外观修改、预览、确认或取消命令。 |
| [`Runtime::readAppearance`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L442) | 产品接口 | Windows | 读取选区或新建对象的默认外观。 |
| [`Runtime::table`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L443) | 产品接口 | Windows | 发送表格命令。 |
| [`Runtime::stickyOptions`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L445) | 产品接口 | Windows | 发送便签命令。 |
| [`Runtime::multi`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L457) | 产品接口 | Windows | 发送多选命令。 |
| [`Runtime::image`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L484) | 产品接口 | Windows | 发送图片命令，可带字节。 |
| [`Runtime::resource`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L519) | 产品接口 | Windows | 发送资源命令，可带字节。 |
| [`Runtime::textIntent`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L560) | 产品接口 | Windows | 提交指定类型的文本意图。 |
| [`Runtime::registerSource`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L604) | 产品接口 | Windows | 注册外部输入源。 |
| [`Runtime::unregisterSource`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L607) | 产品接口 | Windows | 解除外部输入源。 |
| [`Runtime::begin`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L610) | 产品接口 | Windows | 开始外部输入接触。 |
| [`Runtime::submit`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L615) | 产品接口 | Windows | 提交外部输入样本。 |
| [`Runtime::cancel`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L618) | 产品接口 | Windows | 取消外部输入接触。 |

### 会话、事件与能力（4）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::close`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L153) | 产品接口 | Windows | 请求结束会话，关闭前先处理尚未移交的数据。 |
| [`Runtime::state`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L169) | 产品接口 | Windows | 读取文档、相机、选中对象、工具和撤销重做状态。 |
| [`Runtime::dispatchEvents`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L195) | 产品接口 | Windows | 派发待处理的状态与操作事件。 |
| [`Runtime::buildInfo`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L285) | 产品接口 | Windows | 读取 SDK 版本、构建信息、平台和能力位。可用于产品兼容判断。 |

### 数据移交与保存状态（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::attachData`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L198) | 产品接口 | Windows | 接入外部数据层的操作队列，配置容量。 |
| [`Runtime::dataStatus`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L202) | 产品接口 | Windows | 读取操作积压和移交状态。 |
| [`Runtime::nextOperation`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L205) | 产品接口 | Windows | 按游标读取下一条操作包。 |
| [`Runtime::releaseOperations`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L208) | 产品接口 | Windows | 确认外部已接管的操作范围并释放队列占用。 |
| [`Runtime::reportOperationStatus`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L211) | 产品接口 | Windows | 回报本地持久化和云同步进度，二者分别记录。 |

### 快照、回放与协作（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::applyRemoteBatch`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L218) | 产品接口 | Windows | 批量应用远端操作并读取逐条结果。 |
| [`Runtime::applyReplay`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L221) | 产品接口 | Windows | 回放一条历史操作。 |
| [`Runtime::applyReplayBatch`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L222) | 产品接口 | Windows | 批量回放历史操作并读取逐条结果。 |
| [`Runtime::snapshot`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L537) | 产品接口 | Windows | 导出正式文档快照、检查点摘要和提交边界。恢复经创建参数 restore。 |
| [`Runtime::applyRemote`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L540) | 产品接口 | Windows | 应用一条远端操作。 |

### 画板、视口与历史（11）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::undo`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L265) | 产品接口 | Windows | 撤销一次本地编辑。 |
| [`Runtime::redo`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L268) | 产品接口 | Windows | 重做一次已撤销的编辑。 |
| [`Runtime::fit`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L279) | 产品接口 | Windows | 将全部内容适配到视口。 |
| [`Runtime::pan`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L326) | 产品接口 | Windows | 按给定偏移量平移视口。 |
| [`Runtime::zoom`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L329) | 产品接口 | Windows | 围绕指定位置缩放到目标倍率。 |
| [`Runtime::fitSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L332) | 产品接口 | Windows | 将选中内容适配到视口。 |
| [`Runtime::fitObject`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L335) | 产品接口 | Windows | 将指定对象适配到视口。 |
| [`Runtime::readBoardOverview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L412) | 产品接口 | Windows | 读取已提交内容范围和分区摘要，可供缩略图使用。 |
| [`Runtime::export_image`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L546) | 产品接口 | Windows | 将已提交内容导出为 PNG 或 JPEG 图片，支持 jpg 与 jpeg。 |
| [`Runtime::read_background`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L549) | 产品接口 | Windows | 读取画板背景模式、底色和图案颜色。 |
| [`Runtime::set_background`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L550) | 产品接口 | Windows | 修改文档背景，包含点阵、网格、羊皮纸和笔记本等模式。 |

### 选择与对象操作（13）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::copySelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L272) | 产品接口 | Windows | 生成对象剪贴板数据和来源版本戳。 |
| [`Runtime::cutSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L273) | 产品接口 | Windows | 校验复制时获得的版本戳后剪切。 |
| [`Runtime::duplicateSelection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L274) | 产品接口 | Windows | 复制选中对象并可指定偏移。 |
| [`Runtime::pasteObjects`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L275) | 产品接口 | Windows | 粘贴序列化对象数据并可指定偏移。 |
| [`Runtime::remove`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L276) | 产品接口 | Windows | 删除选中对象。 |
| [`Runtime::selectionMode`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L282) | 产品接口 | Windows | 切换点选、框选或套索选择。 |
| [`Runtime::size`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L338) | 产品接口 | Windows | 修改选中对象尺寸。 |
| [`Runtime::transform`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L341) | 产品接口 | Windows | 对选区应用仿射变换。 |
| [`Runtime::lock`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L344) | 产品接口 | Windows | 设置选中对象的锁定状态。 |
| [`Runtime::visible`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L347) | 产品接口 | Windows | 设置选中对象可见性。 |
| [`Runtime::unlock`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L350) | 产品接口 | Windows | 解锁选中对象。 |
| [`Runtime::order`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L353) | 产品接口 | Windows | 将选中内容置顶或置底。 |
| [`Runtime::selection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L356) | 产品接口 | Windows | 读取选中根对象、边界、变换、可用动作和版本。 |

### 绘制工具与笔刷（6）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::presets`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L299) | 产品接口 | Windows | 列出当前引擎支持的笔刷标识和修订号。 |
| [`Runtime::setBrushConfig`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L302) | 产品接口 | Windows | 更新笔刷参数。压力、平滑、材质、激光笔拖尾和消隐参数均走此入口。 |
| [`Runtime::readBrushConfig`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L303) | 产品接口 | Windows | 读取当前笔刷的完整配置。 |
| [`Runtime::brush`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L311) | 产品接口 | Windows | 按笔刷标识和修订号选择笔刷。 |
| [`Runtime::inkOptions`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L314) | 产品接口 | Windows | 设置笔宽、不透明度和颜色。 |
| [`Runtime::eraserOptions`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L317) | 产品接口 | Windows | 切换整对象擦除或局部擦除，设置直径。 |

### 外观与预览（1）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::appearance`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L320) | 产品接口 | Windows | 修改基础填充、边框、线宽与透明度，可指定作用于当前选择。 |

### 分区与组合（14）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::createSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L362) | 产品接口 | Windows | 创建分区。 |
| [`Runtime::wrapInSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L366) | 产品接口 | Windows | 将对象包入分区。 |
| [`Runtime::releaseSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L370) | 产品接口 | Windows | 解除分区。 |
| [`Runtime::reparent`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L373) | 产品接口 | Windows | 更改对象的父级。 |
| [`Runtime::resizeSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L377) | 产品接口 | Windows | 调整分区边界。 |
| [`Runtime::renameSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L380) | 产品接口 | Windows | 更新分区标题。 |
| [`Runtime::setSectionTitleEditor`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L383) | 产品接口 | Windows | 设置标题的画布内、面板或关闭编辑状态。 |
| [`Runtime::selectSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L386) | 产品接口 | Windows | 选择指定分区。 |
| [`Runtime::selectSectionChildren`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L389) | 产品接口 | Windows | 选择指定分区的子对象。 |
| [`Runtime::enterGroup`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L392) | 产品接口 | Windows | 进入组内编辑。 |
| [`Runtime::leaveGroup`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L395) | 产品接口 | Windows | 离开组内编辑。 |
| [`Runtime::group`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L398) | 产品接口 | Windows | 组合选中的对象。 |
| [`Runtime::ungroup`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L405) | 产品接口 | Windows | 解散组合。 |
| [`Runtime::readSection`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L415) | 产品接口 | Windows | 查询分区边界、成员与标题布局。 |

### 文字、字体与输入法（13）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::readTextCreationDefaults`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L418) | 产品接口 | Windows | 读取新建文字和首次添加标签的字体、颜色默认值。 |
| [`Runtime::setTextCreationDefaults`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L421) | 产品接口 | Windows | 设置文字创建默认值。 |
| [`Runtime::textSnapshot`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L543) | 产品接口 | Windows | 读取文本编辑、选区、输入法和格式快照。 |
| [`Runtime::fonts`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L552) | 产品接口 | Windows | 读取字体资源目录。 |
| [`Runtime::importFont`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L555) | 产品接口 | Windows | 导入字体字节，可指定回退字体。 |
| [`Runtime::textFormat`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L571) | 产品接口 | Windows | 应用字体、字号、颜色、对齐和装饰等格式。 |
| [`Runtime::createText`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L574) | 产品接口 | Windows | 在指定位置创建文字。 |
| [`Runtime::editText`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L577) | 产品接口 | Windows | 进入指定对象的文字编辑。 |
| [`Runtime::editTextAt`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L580) | 产品接口 | Windows | 从画布位置进入文字编辑。 |
| [`Runtime::finishText`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L583) | 产品接口 | Windows | 尝试结束编辑并返回是否已完成。 |
| [`Runtime::completeComposition`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L586) | 产品接口 | Windows | 尝试结束输入法组合并报告结果。 |
| [`Runtime::selectText`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L589) | 产品接口 | Windows | 设置文本选择范围。 |
| [`Runtime::replaceText`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L595) | 产品接口 | Windows | 替换文本或指定范围内的内容。 |

### 连线、便签与路径（10）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::createConnector`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L427) | 产品接口 | Windows | 创建直线、曲线或折线，支持对象附着和端点装饰。 |
| [`Runtime::readConnectorDefaults`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L431) | 产品接口 | Windows | 读取新建连线默认路径和端点参数。 |
| [`Runtime::setConnectorEndpoint`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L432) | 产品接口 | Windows | 更新一端的位置或附着对象。 |
| [`Runtime::setConnectorDecoration`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L433) | 产品接口 | Windows | 设置起终点装饰，可作用于默认值或目标对象。 |
| [`Runtime::connectorRouting`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L434) | 产品接口 | Windows | 设置直线、曲线、折线与弯曲量。 |
| [`Runtime::readConnector`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L438) | 产品接口 | Windows | 读取端点、路径、路由状态及端点编辑结果。 |
| [`Runtime::createVectorPath`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L448) | 产品接口 | Windows | 从路径命令和填充规则创建矢量路径。 |
| [`Runtime::readVectorPath`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L449) | 产品接口 | Windows | 读取路径命令、变换、填充规则和外观。 |
| [`Runtime::createSticky`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L450) | 产品接口 | Windows | 创建便签并返回对象 ID。 |
| [`Runtime::readSticky`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L454) | 产品接口 | Windows | 读取当前便签的尺寸等信息。 |

### 表格（1）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::readTable`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L444) | 产品接口 | Windows | 读取表格结构、当前单元格、文字和网格样式。 |

### 多选与权限（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::readMulti`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L460) | 产品接口 | Windows | 读取多选属性、混合值、适用范围和排除原因。 |
| [`Runtime::permission`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L463) | 产品接口 | Windows | 设置宿主提供的编辑权限上下文。 |
| [`Runtime::multiValues`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L466) | 产品接口 | Windows | 按属性号和版本戳查询适用对象的值。 |
| [`Runtime::multiSet`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L473) | 产品接口 | Windows | 校验适用列表和版本戳后批量改属性。 |
| [`Runtime::multiStrokeWidth`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L480) | 产品接口 | Windows | 批量设置选中对象的线宽。 |

### 图片与裁剪（9）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::importImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L487) | 产品接口 | Windows | 导入 PNG、JPEG 或 WebP 图片。 |
| [`Runtime::replaceImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L490) | 产品接口 | Windows | 替换目标图片，可携带完整目标版本。 |
| [`Runtime::readImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L493) | 产品接口 | Windows | 读取当前图片和可编辑状态。 |
| [`Runtime::readCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L496) | 产品接口 | Windows | 读取裁剪会话和当前区域。 |
| [`Runtime::resizeImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L499) | 产品接口 | Windows | 调整图片尺寸，可指定自由拉伸。 |
| [`Runtime::beginCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L506) | 产品接口 | Windows | 开始裁剪，返回会话令牌。 |
| [`Runtime::updateCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L509) | 产品接口 | Windows | 预览新的裁剪区域、尺寸与倍率。 |
| [`Runtime::commitCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L513) | 产品接口 | Windows | 提交当前裁剪。 |
| [`Runtime::cancelCrop`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L516) | 产品接口 | Windows | 退出并取消裁剪。 |

### 资源管理（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`Runtime::resourceToken`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L522) | 产品接口 | Windows | 取得当前资源令牌。 |
| [`Runtime::resourceManifest`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L525) | 产品接口 | Windows | 获取资源目录、修订和绑定信息。 |
| [`Runtime::readResourceBytes`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L528) | 产品接口 | Windows | 读取已绑定资源的字节。 |
| [`Runtime::resourceReceipt`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L531) | 产品接口 | Windows | 查询资源提交或交付的回执。 |
| [`Runtime::publishResource`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/include/axiom/axiom.hpp#L534) | 产品接口 | Windows | 用匹配的资源令牌提交资源字节。 |

## Demo 与宿主（29 项）

### RN 根导出兼容项（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`createDemoCreationAppearance`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-controls.d.mts#L173) | Demo 辅助 | RN | 封装 Demo 新建对象的外观默认值切换。 |
| [`describeDemoImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-controls.d.mts#L164) | Demo 辅助 | RN | 根据图片字节推断文件名及 MIME。 |
| [`positionDemoShapeToolbar`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-controls.d.mts#L165) | Demo 辅助 | RN | 根据选区和可用空间摆放 Demo 的浮动条。 |
| [`resolveDemoBrushChoices`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-controls.d.mts#L172) | Demo 辅助 | RN | 从引擎笔刷列表生成 Demo 按钮选项。 |
| [`resolveDemoSelectionToolbar`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-controls.d.mts#L163) | Demo 辅助 | RN | 为选择类型决定显示哪条工具栏。 |

### RN 的 ./demo 入口（3）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`App`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/example.tsx#L1487) | Demo 辅助 | RN | RN Demo 默认组件。 |
| [`AxiomDemo`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/example.tsx#L1740) | Demo 辅助 | RN | 为传入的 Controller 呈现单板 Demo。 |
| [`AxiomDemoBoards`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/example.tsx#L1259) | Demo 辅助 | RN | 管理 Demo 多板、切换和诊断恢复。 |

### DemoFileHost 适配器（8）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`files.readFont`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/demo-file-host.ts#L7) | Demo 辅助 | RN | 可选 Demo 宿主字体加载器。 |
| [`files.pickImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/demo-file-host.ts#L8) | Demo 辅助 | RN | 可选 Demo 图片选择器。 |
| [`files.shareImage`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/demo-file-host.ts#L9) | Demo 辅助 | RN | 可选 Demo 图片分享或保存。 |
| [`files.pickDiagnostic`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/demo-file-host.ts#L10) | Demo 辅助 | RN | 可选原生文件选择器，读取 .axiom-debug。 |
| [`files.shareDiagnostic`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/demo-file-host.ts#L11) | Demo 辅助 | RN | 可选原生分享或保存接口，写出 .axiom-debug。 |
| [`files.diagnosticFonts`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/demo-file-host.ts#L12) | Demo 辅助 | RN | 提供可按散列恢复的字体资源索引。 |
| [`files.diagnosticCompression.gzip`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.d.mts#L14) | Demo 辅助 | RN | 可选的诊断快照压缩或解压接口。 |
| [`files.diagnosticCompression.gunzip`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.d.mts#L15) | Demo 辅助 | RN | 可选的诊断快照压缩或解压接口。 |

### 诊断文件实现（8）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`readSettledBoard`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.d.mts#L39) | Demo 辅助 | Web · RN | 读取可安全生成诊断文件的画板状态。 |
| [`diagnosticRestoreOptions`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.d.mts#L40) | Demo 辅助 | Web · RN | 从诊断快照和文件头生成创建参数。 |
| [`captureBoardBytes`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.d.mts#L42) | Demo 辅助 | Web · RN | 组合快照、资源与视口，生成诊断文件字节。 |
| [`readBoardBytes`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.d.mts#L44) | Demo 辅助 | Web · RN | 解析诊断文件字节。 |
| [`restoreBoardResources`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.d.mts#L45) | Demo 辅助 | Web · RN | 补齐诊断文件引用的资源。 |
| [`restoreBoardView`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.d.mts#L46) | Demo 辅助 | Web · RN | 恢复诊断文件保存的相机。 |
| [`captureBoardFile`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.mjs#L145) | Demo 辅助 | Web | Web Demo 生成诊断文件 Blob。 |
| [`readBoardFile`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-board-file.mjs#L171) | Demo 辅助 | Web | Web Demo 读取并解析诊断文件。 |

### 宿主内部实现（5）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`windowsCanvasResolution`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/demo-platform.tsx#L28) | Demo 辅助 | RNW | RNW Demo 查询或修改渲染分辨率上限。没有对应的 Controller 方法。 |
| [`resolveDemoDrawingPreset`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/demo-controls.mjs#L833) | Demo 辅助 | Web · RN | 选择标准绘图或手绘草图，组合文字和外观默认值。 |
| [`createDemoBoardHost`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/demo-boards.mjs#L3) | Demo 辅助 | Web | Web Demo 管理多个画板及切换。 |
| [`installDemoDiagnostics`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/demo-diagnostics.mjs#L85) | Demo 辅助 | Web | 加载 Web Demo 的缓存面板和文件操作。 |
| [`openDemoRuntime`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/web/demo-diagnostics.mjs#L50) | Demo 辅助 | Web | 按目标档位创建新的 Web Runtime，恢复资源与视口。 |

## 配置与边界（14 项）

### 配置项与内部命令（14）

| 函数或配置 | 分类 | 平台 | 用途 |
|---|---|---|---|
| [`diagnostics.cacheProfile`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L178) | 公开诊断 | 全平台 | 创建或恢复时可选，省略则使用平台策略。不是可调用函数。 |
| [`restore`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/api/axiom.d.mts#L203) | 产品接口 | Web · RN | 以原始文档 ID 和快照恢复会话，资源由宿主补齐。没有独立 restoreSnapshot()。 |
| [`windowsInkPreview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/controller.ts#L72) | 平台扩展 · 分支新增 | RNW | RNW 会话启动配置，附着后还可以 configure。 |
| [`androidInkPreview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/react-native/src/controller.ts#L71) | 平台扩展 · 分支新增 | RN Android | Android 会话启动配置，附着后还可以 configure。 |
| [`windowsRoundInk`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/host_contract.md#L120) | 平台扩展 | Windows | 原生 Windows 子窗口启用 InkPresenter 的入口，RNW 默认代为启用。 |
| [`windowsBoardInkPreview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/README.md#L70) | 平台扩展 | Windows | 传统 Windows 子窗口预览开关。启用后默认蓝色半透明预览。 |
| [`windowsInkReleaseHoldMs`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/README.md#L87) | 平台扩展 | Windows | 传统启动选项，设置正式画面接手后的停留时长。 |
| [`windowsAnnotationOverlay`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/README.md#L124) | 平台扩展 | Windows | Windows 桌面批注宿主。 |
| [`windowsAnnotationInkPresenter`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/README.md#L151) | 平台扩展 | Windows | 在桌面批注宿主使用 InkPresenter。 |
| [`windowsAnnotationInkPresenterClearOnRelease`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/README.md#L167) | 平台扩展 | Windows | 兼容选项，批注预览在抬笔时清除。 |
| [`windowsAnnotationInkPresenterBluePreview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/README.md#L172) | 调试对照 | Windows | 批注宿主观察延迟用的蓝色预览，属于 Windows 专用启动配置。 |
| [`windowsAnnotationNativeInk`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/windows/README.md#L178) | 调试对照 | Windows | 批注对比图层，与 InkPresenter 模式互斥。 |
| [`windowsInkPreview`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/docs/planning/sdk/windows-consumer-v1.md#L78) | 平台扩展 · 分支新增 | Windows | Windows DLL 及原生宿主的可选配置对象。通过 windowsInkPreview 命令的 read / configure 操作读写。 |
| [`windowsCanvasResolution`](https://github.com/Mostorm-Labs/axiom/blob/1d0cd20e8952804717aa3d2a40c1053d141569b2/sdk/native/host_contract.md#L26) | 内部调试 | RNW | 原生桥的私有 Demo 命令。没有对外的类型化 Controller 入口。 |
