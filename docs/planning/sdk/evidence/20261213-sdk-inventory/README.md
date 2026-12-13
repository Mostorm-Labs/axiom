# Axiom SDK 接口清单

2026-12-13 更新。[离线检索页](Axiom-SDK.html)支持平台、功能、用途和版本筛选。[完整 CSV](Axiom-SDK.csv) 可供产品侧核对。[验收记录](acceptance.md)列出本次验证、历史实测和未验证项。

已发布的 [2.2.0.123](https://github.com/Mostorm-Labs/axiom/releases/tag/v2.2.0) 包含两端默认加速、配置读写和 Windows 合成修复。清单以 [68f22a0e2](https://github.com/Mostorm-Labs/axiom/tree/68f22a0e21e76072026c14602a5f699b8c42e6bc) 为开发基线，另外标出本工作树新增的状态订阅。**2.2.0.123 没有新增的订阅入口、回退原因和恢复次数。** 旧版本以 [12 月 12 日的清单](../20261212-sdk-inventory/README.md) 记录其当时行为。

## 接口范围

| 层级 | 数量 | 产品接入方式 |
|---|---:|---|
| Web 与 RN 共享实例 | 145 | 141 个产品方法，4 个公开诊断方法。按完整路径去重 |
| Web 工厂与锚点 | 3 + 8 | 创建 Runtime、Controller、锚点层及操作锚点 |
| RN | 1 个工厂、1 个组件 | `createNativeController` 和 `AxiomCanvasView` |
| RN 平台加速 | 3 + 3 | RNW 用 `windowsInkPreview`，Android 用 `androidInkPreview`。各有 read、configure、新增 subscribe |
| Android View | 9 个入口 | 会话、画板绑定和回调。独立于 React Native |
| Native C | 13 + 2 | 共用 13 个，Android 另有输入反馈和帧反馈 |
| 传统 Windows C | 16 | DLL 同时提供 13 个通用 Native C 入口。新事件沿用现有导出 |
| Windows C++ | 148 | 调用方编译的 Runtime 封装，含画板配色和 Skia 预览色读写 |

同一能力可以有多种语言绑定。目录还列出启动配置、组件、构造入口、宿主和 Demo 工具，不能把所有行数相加作为独立能力数量。

## 产品与调试边界

| 用途 | 入口 | 范围 |
|---|---|---|
| 产品显示配色 | `readBoardColorMode`、`setBoardColorMode` | 视图级亮色和深色，保留文档与导出颜色 |
| 产品笔迹加速 | 平台的 read、configure、subscribe | 查询、选择是否开启、给宿主 UI 提示可用性。调试面板也可用 configure 覆盖颜色、笔型或时机 |
| 公开诊断 | `diagnostics.readCacheProfile`、`diagnostics.readCacheUsage` | 查询档位、预算和缓存用量。档位通过启动选项 `diagnostics.cacheProfile` 选择 |
| 公开诊断 | `diagnostics.readInkPreviewColor`、`diagnostics.setInkPreviewColor` | 只控制 Skia 预览色，传 null 恢复跟随。Windows Ink 和朗国预览各有独立配置 |
| Demo 和宿主 | `.axiom-debug`、笔盘标记、预设、文件选择器、窗口调试 | 由 Shell 组合公开能力。诊断文件不带渲染缓存，导入后受本机档位约束 |

## 两端正式默认值

普通 Windows 子窗口只需传文档 ID，桌面批注只需打开 `windowsAnnotationOverlay`。RNW、原生 Android View 与 RN Android 在兼容设备上默认尝试加速。S65 采用画板内 `surface`，普通 Android 继续使用 EGL。Windows 无可用预览层时继续走常规输入和 Skia。

| 字段 | 默认行为 |
|---|---|
| `enabled` | true，表示请求开启。实际可用性看 status |
| `brushMode` | round，仅定宽圆头和压力圆头 |
| `color`、`opacity` | brush，跟随当前笔色和颜色 Alpha 乘整笔不透明度 |
| 笔宽 | 随当前基础笔宽、视口缩放和像素密度变化。修改粗细不退出圆头笔加速 |
| `showDelayMs` / `hideAfter` / `hideDelayMs` | 0 / presented / 0，正式画面接手后不额外停留 |

主动关闭使用平台配置中的 `enabled: false`。部分修改保留其他字段，关闭再开启也保留已有覆盖。蓝色和 0.48 属于调试对照值。调速、压力、收尖与最终提交仍由 Runtime 处理。

## 状态订阅 · 开发版

```ts
const preview = controller.windowsInkPreview ?? controller.androidInkPreview;
const unsubscribe = preview?.subscribe?.(event => {
  updatePenTray(event.status, event.reason, event.recoveryCount);
});
// 页面卸载或切换控制器
unsubscribe?.();
```

| 消费者 | 注册与释放 | 派发 |
|---|---|---|
| [RN 和 RNW](../../../../../sdk/react-native/README.md) | `preview.subscribe(listener)` 返回退订函数 | 控制器现有事件循环按会话合并读取。无需打开面板 |
| [原生 Android](../../../../../sdk/android/README.md) | `session.subscribeInkPreview(listener)`，用返回的 `AutoCloseable.close()` 退订 | 主线程异步通知，每个订阅者持有独立 JSON 副本 |
| [Windows DLL、WPF 与批注](../../windows-consumer-v1.md) | 检查 `windowsInkPreviewEvents`，以掩码 4 调用 `axiom_subscribe`，保留 64 位令牌和委托，`axiom_unsubscribe` 退订 | 所有者线程调用 `axiom_dispatch_events`。回调期间复制借用的 UTF-8 JSON，返回后再更新 UI |
| [Windows C++](../../../../../sdk/windows/README.md) | `Runtime::subscribe(AXIOM_EVENT_INK_PREVIEW, listener)`，`unsubscribe(token)` | `frame()` 或 `dispatchEvents()` |

首个回调提供当前快照。后续仅在设置、状态、原因或恢复次数变化时通知，短时间变化可合并。状态属于会话，关闭后停止回调，不进入同步、Undo 或快照。裸 Native C 没有新增订阅符号。Web 和 Apple 不提供这两个平台的加速入口。

| status | 含义及 UI 建议 |
|---|---|
| ready | 预览层已就绪。当前笔型适用且不透明度大于零时显示小绿点。单笔仍须通过平台输入判定 |
| unavailable | 加速层不可用。Demo 对当前适用笔型显示琥珀点，常规书写保留。RN 读取失败时缺少 settings，隐藏标记 |
| unsupported、disabled | 设备或宿主不支持、用户主动关闭。隐藏标记 |
| starting、detached | 初始化中或视图未挂接。隐藏标记 |

`reason` 可能为 `deviceUnsupported`、`hostUnsupported`、`presenterUnavailable`、`driverUnavailable` 或 `requestFailed`，正常状态为 null。RN 查询失败与设备失败分开报告，查询失败不增加原生恢复次数。`recoveryCount` 记录会话中从故障恢复到就绪的次数。普通启动、视图正常重挂和开关切换不计入。即使两次观察都显示 ready，也能通过计数发现中间发生过恢复。
