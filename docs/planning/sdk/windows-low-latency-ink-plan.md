# Windows 低延迟绘制实施计划

初版于 2026-12-08 编写，原调研基线为 `334bb047077752d1b93e9188d37a7cd0048a7691`。
2026-12-13 更新。普通 HWND、批注与 RNW 已接入 Windows Ink，默认仅加速圆头笔，跟随笔刷颜色、有效不透明度和基础笔宽。
RNW 已在 Windows 11 大屏验证连续书写和缩放。新增状态订阅的 Windows 运行验证与物理延迟分位测量仍待完成。
详见[分版本验收记录](evidence/20261213-sdk-inventory/acceptance.md)。当前架构依据由
[manifest](../../notion/manifest.yaml) 定位，架构边界依据
[Architecture Baseline v0.4](../../notion/authority/05-runtime-architecture/axiom-architecture-baseline-v0.4.md)。
各阶段的性能结论随实测证据更新。

## 目标与产品场景

两个应用主要运行在 Windows 11。目标是降低实笔输入到可见笔迹的 P95 延迟，改善
连续快速书写，并在抬笔、主画布接管、取消和窗口生命周期变化时保持笔迹连续。

| 场景 | 实施方向 | 产品验证入口 |
| --- | --- | --- |
| RNW 封装 Axiom SDK 的画布应用 | 保留共享 InkEngine、文档及编辑行为，优化 Windows 原生预览调度与呈现 | 真实 RNW/Fabric 应用中的 `AxiomCanvasView` |
| Windows 屏幕批注笔应用 | 在透明批注窗口中复用共享预览优化，对照系统原生墨迹表现 | 真实批注产品的透明顶层窗口 |

批注应用是否采用系统笔形，需要结合其自定义笔刷、文档及撤销需求决定。需要复用
Axiom 文档和笔刷的功能继续走共享 Runtime；标准墨迹原型用于比较手感和评估原生
实现。批注产品的入口位于 [Windows 批注应用](../../../apps/windows_annotation/README.md)。
使用该应用的透明窗口验证批注场景，并记录原型与产品验收各自覆盖的路径。

## 已确认的实施顺序

| 阶段 | 交付内容 | 当前状态 |
| --- | --- | --- |
| 0 | 两个宿主的可重复基线、分段时序及实笔测量方法 | 已有交互、像素与合成回归，待采集物理延迟分布 |
| 1 | 两端可共享的 Windows 预览调度优化 | 共享交接、图层同步和自动恢复已落地，原计划的独立调度实验仍待验 |
| 2 | 与原生 `InkDesktopHost/InkPresenter` 做同条件对照 | 已接入，待做同条件时延比较 |
| 3 | 分别评估 delegated ink trail 和 Direct2D 的增量收益 | 待执行 |
| 4 | 在真实 RNW 与透明批注窗口中完成回归和验收 | 两种窗口均已做功能回归，新增状态回调待复测 |

阶段 0 先固定测量方法与源码/产物身份。阶段 1 保留改动前后对照。阶段 2 提供系统
原生参考。阶段 3 的两个实验分别比较，记录各自带来的变化。每个阶段完成后更新
本计划中的结果和证据链接。

## 当前实现与原始调研范围

[WindowsInkHandoff](../../../sdk/windows/windows_ink_handoff.cpp) 统一笔型、颜色、宽度和交接判定。
[Windows 原生画板](../../../sdk/windows/native_platform.cpp) 和 [RNW 平台适配器](../../../sdk/native/src/windows_surface.cpp) 各自管理窗口。
普通画板、批注与 RNW 的实际启动配置及回调边界见[消费者契约](windows-consumer-v1.md#windows-ink-preview-settings)。

以下表格和实验设计保留初版调研上下文。

| 模块/入口 | 源码中确认的现状 | 对实施的影响 |
| --- | --- | --- |
| [RNW 控件](../../../sdk/react-native/windows/AxiomCanvasView.h) | `WM_POINTER` 直接调用 `axiom_native_input`；16 ms `WM_TIMER` 调用 `axiom_native_frame` | 覆盖 RNW 的输入通知和帧泵 |
| [RNW 控制桥](../../../sdk/react-native/windows/AxiomModule.h) | Session 创建和控制命令调度到 RN UI dispatcher | 保持 Session 的 owner-thread 调用约束 |
| [native Session](../../../sdk/native/src/native_session.cpp) 与 [native 平台](../../../sdk/native/src/skia_native_platform.cpp) | 校验 owner 线程、attachment generation，并服务共享帧机会 | 在此接入共用的私有预览调度和回执 |
| [普通 Windows SDK](../../../sdk/windows/native_platform.cpp) 与 [WindowsRuntimeAdapter](../../../runtime/platform/windows/windows_runtime_adapter.cpp) | 独立的窗口适配入口，也有 16 ms 帧服务 | 与 RNW 同时接入共用 Windows 实现 |
| [Windows native surface](../../../sdk/native/src/windows_surface.cpp) 与 [D3D12 provider](../../../runtime/platform/windows/windows_d3d12_surface_provider.cpp) | canonical/preview 各有 D3D12、Skia 和 DirectComposition 资源；canonical acquire 可能等待 fence 8 ms | 评估缓冲可用信号、提交排队和 context 线程归属 |
| [Composition 帧协调](../../../runtime/composition/src/runtime_composition.cpp) | 同一次帧服务中，canonical 工作先于 dirty preview；现有 render/ack 入口检查 owner 线程 | 明确拆分预览捕获、呈现和 owner 确认的内部路径 |
| [编辑 Runtime](../../../runtime/interaction/src/canvas_editing_runtime.cpp) 与 [预览渲染器](../../../runtime/render/src/skia_renderer.cpp) | 发布预览几何并维护生命周期；部分预览有 CPU Raster scratch | 保留共享几何；通过测量区分调度成本和栅格化成本 |

以上是源码观察，尚未给出各路径的实测耗时占比。

编辑与提交继续遵循现有链路：平台采集 → InputRouter/InteractionSession → 共享
InkEngine → OperationEngine → SemanticDocument，Scene/Render 提供派生显示状态。
平台侧消费共享预览结果，保持 Runtime 对平滑、压力、预测、编辑和 History 的所有权。

一期采用 Runtime/平台内部实现，保持现有 C/POD ABI、native C 桥、JS/TS 消费入口、
opaque token 和 buffer 所有权规则。实施需同时对照
[Windows consumer contract](windows-consumer-v1.md)、
[JS contract](js-v1-contract.md)、[Shell/Axis contract](shell-axis-preview-contract.md)
和 [RN 设计记录](react-native/design.md)，结合实际代码区分文档状态。
如后续实验需要新增消费者选项，应先具体定义其 DTO、版本、错误、线程和生命周期
语义，并补齐声明、绑定及外部消费者验证。

## 阶段 0：基线与测量

固定同一台 Win11 设备、输入笔、显示器刷新率/DPI、窗口尺寸、笔刷参数、画布内容和
构建配置进行 A/B。记录实际 Windows build、GPU/驱动、输入设备、源码 SHA、DLL、
RNW 适配层、资源和包的哈希，RNW 版本以实际消费工程为准。

基线覆盖真实 RNW 应用和透明批注宿主。原生 `InkPresenter` 的窗口在阶段 2 加入。
开发机当前为 Windows 10，其接口探测记录用于开发环境说明；Win11 验收在目标设备
执行。历史 RNW 报告按原有日期、源码和覆盖范围引用。

| 指标 | 采集方法 | 用途 |
| --- | --- | --- |
| 实笔输入到可见笔迹的 P50/P95/P99 | 高速录像或可校准的等效物理测量，说明采样、点位匹配、时间起点/终点及误差 | 主要用户体验指标 |
| 系统样本到 owner 接收 | `POINTER_INFO.PerformanceCount` 与接收 QPC；记录低精度时间回退 | 识别输入排队延迟 |
| owner 接收到预览 GPU 提交 | 按样本/预览 revision 关联的内部时序 | 区分笔刷计算、调度和提交成本 |
| GPU 提交到平台显示事件 | 适用的 ETW/PresentMon/DXGI 记录，注明证据类型和时间来源 | 分析呈现排队，单独报告显示代理指标 |
| 调度和资源成本 | pending/in-flight 数、快照替换、重试、UI stall、CPU/GPU、内存及闲置唤醒 | 检查背压和资源回归 |

帧记录与原始输入通过完整 work identity/revision 关联。记录实际样本量、重复轮次和
异常样本处理，按设备、刷新率、宿主和用例分别汇总。先评估诊断开销，再对比同配置
产物；已有私有 frame timing 可作为起点，补齐预览分段信息。

`Present` 返回、提交计数和 GPU fence 分别记录其含义。物理屏显测量缺失时明确记录
待验证；可继续开展软件分段分析。

## 阶段 1：共享 Windows 预览调度

### 输入通知与 owner 工作

在输入被现有 Runtime 接纳后合并一次预览工作通知，按需唤醒呈现路径。定时器承担
保底重试、动画和维护工作。确认样本按原有顺序进入共享 owner，Down/Up/Cancel、
source/pointer generation、压力和 coalesced history 得到完整处理。

在 Composition 内部将预览捕获与昂贵 canonical 工作的调度解耦，及时发布已经准备
好的预览，同时保持 canonical 工作的推进和提交后交接。根据阶段 0 的时序处理
owner 上的长任务；独立呈现线程仍依赖 owner 及时产出几何，应分别报告两部分延迟。

### 私有预览呈现线程

现有 `RuntimeCompositionCore::renderPreviewPresentation` 检查 owner 线程。实施时
在既有 Composition/Render owner 内部增加明确的异步工作交接，形成三个步骤：

1. owner 校验状态、捕获不可变几何和样式，绑定 work 身份及所需资源生命周期。
2. 私有呈现线程消费快照，独占对应 Skia context、预览 renderer/cache 和 GPU 提交资源。
3. owner 收到完成事件，核对原始 work 后处理回执、重试、superseded 和交接。

工作线程通过内部工作记录访问所需呈现资源，Session/Facade 调用继续在 owner 线程
执行。窗口定位、焦点和 HWND 生命周期在窗口 owner 上协调。先定义 provider/resource
lease 与失效协议，再启用并发呈现。

快照队列采用有界设计，初始目标为一个正在执行的快照和一个可替换的待执行快照。
替换限于派生预览状态，快照包含当前有效会话及等待 canonical 接管的完整预览。
生命周期事件保持顺序，队列容量及资源占用有诊断记录。

工作身份复用并完整保留 `runtimeInstanceId`、`viewId`、`lifetimeGeneration`、
`attachmentEpoch`、`workId`、`contentRevision`、`displayRevision`、
`surfaceGeneration` 和 `metricsGeneration`。旧 attachment、resize、restore、cancel
或 close 前产生的完成事件在 owner 上按原有身份规则处理。

### DXGI、资源与交接

- 对预览交换链评估 `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT`，在支持的
  路径上使用 `SetMaximumFrameLatency(1)`，按可用信号提交最新快照并记录重试。
- 保留正确的 backbuffer/fence 保护。canonical acquire 等待改为可调度的可用状态或
  retry，并持续保留 dirty demand。输入回调保持短小，检查 `Present(0, 0)` 的实际等待。
- resize、DPI、lost/rebind、最小化、detach 和 close 先失效旧工作，再协调资源释放和
  新代资源。销毁时校验 GPU 使用期与窗口消息依赖，避免 UI/呈现线程互相等待。
- 通过有证据的 canonical 显示回执和 Render coverage 判断产生 `CanonicalVisible`，
  随后退役对应预览。实现时复核当前 Windows 适配层以 `presentCount` 确认呈现的路径，
  明确其提交事实与 qualified 显示证据之间所需的平台关联。

该阶段让 RNW native 平台与普通 Windows SDK 共用呈现调度实现；产品宿主分别负责
RNW 布局/控件和批注窗口的置顶、命中、输入模式与显示区域。

完成条件是两条入口都接入、生命周期回归通过，并在同条件基线上确认 P95 的改善。
同时报告 P99、CPU/GPU、内存和功耗代理指标的变化。没有改善的用例继续保留剖析结果，
据此调整实现。

## 阶段 2：原生 InkPresenter 对照

使用 `InkDesktopHost/InkPresenter` 和 DirectComposition 建立标准圆笔、荧光笔的原生
参考窗口，测量系统 wet ink 与 custom drying。保持设备、显示设置和书写任务与基线
一致，记录可比笔宽、颜色、压力设置以及系统平滑造成的外观差异。

对照分别覆盖空白背景、批注窗口和主界面繁忙时的连续书写，报告实笔 P95、抬笔交接、
长笔画和多笔输入的实际支持范围。进入 SDK 集成前确认原生笔形与共享笔刷结果的
可表达性；系统产生的 Stroke 或预测结果按其明确职责处理，canonical 编辑沿共享
Runtime 和 OperationEngine 提交。

RNW 当前使用 `Microsoft.UI.Composition` 和子 HWND。`CoreInkPresenterHost` 的
`RootVisual` 属于 `Windows.UI.Composition`。实验优先沿既有 HWND/DirectComposition
边界接入，并记录采用其他宿主方式时所需的 composition 互操作。

交付原生参考与阶段 1 的同条件数据、视觉差异、交接问题和接入成本，据此决定批注
产品采用系统墨迹还是共享 Axiom 预览。

## 阶段 3：原生后端增量实验

### Delegated ink trail

先在 Win11 24H2+ 测试 `IDCompositionInkTrailDevice` 接口、trail 创建和实际合成。
24H2 是参考 Chromium 闪烁修复经验的初始实验范围，API 和驱动能力仍做运行时探测。
较早 Win11、接口不可用或能力验证失败时使用经过验证的现有预览路径。

优先选择能由系统点位/半径精确表达的圆笔尾迹，明确笔刷适用集合。Axiom 保持预测
和笔刷语义的 owner；实验前定义系统 prediction 与共享预测的协调方式。按平台 token
和既有 work identity 关联尾迹更新/移除，验证 DPI、裁剪、多屏、压力、撤销、取消及
canonical 接管时的连续性。交付收益数据和启用条件。

### Direct2D

单独评估 Direct2D + DirectComposition 预览。对可等价表达的曲线使用 `ID2D1Ink` /
`DrawInk` 增量段；共享轮廓可评估 D2D Geometry。输入为共享 InkEngine 已生成的几何
和样式，并与当前 Skia 输出核对。

测量 CPU 栅格化、增量更新、GPU 提交、资源互操作和屏显延迟，评估 D3D11/D2D 设备
与现有 D3D12 canonical 层并存的成本。材质、透明混合、尾部回滚和笔形差异列入结果。
后端选择以功能覆盖、视觉一致性、实测延迟及维护成本共同决定。

## 两个宿主的验证矩阵

| 用例 | RNW 应用 | 透明批注窗口 |
| --- | --- | --- |
| 空白场景的起笔、快速长线、转折和连续多笔 | 记录实笔延迟分布 | 记录实笔延迟分布 |
| 复杂画布/背景持续变化 | 图文混排场景、UI 控件更新 | PPT 翻页、视频或桌面内容变化 |
| 标准圆笔、压力、荧光笔、材质笔 | 按 SDK 支持范围验证 | 按产品/后端支持范围验证 |
| 抬笔交接、取消、Undo/Redo、擦除 | 检查连续性、残影和 History | 检查连续性、残影和批注结果 |
| resize、最小化恢复、DPI 和多显示器切换 | 包含 Fabric 布局和 RN 控件命中 | 包含置顶、输入模式切换和窗口命中 |
| pending 时 detach/rebind、lost、close、迟到回执 | 校验完整身份及资源生命周期 | 校验完整身份及资源生命周期 |

自动回归针对并发与交接产生的具体风险，优先复用现有测试并补充必要用例，覆盖
迟到/重复/foreign 完成、快照 superseded、多会话保留、资源失效、错误重试和关闭。
SDK 检查使用真实导出调用和匹配的产物，检查 DLL/native C 桥、包内容和外部消费者。
共享 Runtime 改动执行受影响的 Native 和 Web/WASM 回归，各平台资格分别记录。

性能验收比较同设备、同条件、同测量方法的 P95，要求改善超过测量分辨率/误差，
P99 及连续书写和交接没有可复现退化。绝对毫秒目标在取得阶段 0 基线后明确记录。
各组保留样本量、分辨率、原始数据和失败项，避免跨设备合并掩盖退化。

## 构建与证据

普通构建通过 `tools/setup_build_environment.py` 消费锁定的 Semantic SDK Store，
Windows Skia 使用 `r1-full-skia-sdk.lock.json` 的已发布包。复用其环境 facts，构建
匹配的 Runtime DLL、RNW 适配层和资源；消费者验证使用对应产物。Store/cache 检查
包含 offline 再解析。依赖用法见 [Semantic SDK Store](../../semantic-sdk-store.md)。

后续每次运行在 `docs/planning/sdk/evidence/<日期>-windows-ink-<run-id>/` 保存记录，
其内容包括源码/产物身份、硬件和 OS、消费者工程身份、测量工具/方法/误差、原始
轨迹与录像索引、分布汇总、功能检查结果、失败/待验证项和各阶段决策。表中产品
验证入口与实验宿主明确对应。生成证据后在本文件追加实际链接。

| 工作项 | 当前结果 |
| --- | --- |
| 实施顺序和两个目标场景 | 用户已确认 |
| 当前路径与 ownership 调研 | 已完成，源码基线见文首 |
| Win11 基线和物理测量 | 大屏功能已测，物理延迟分布待测 |
| 共享预览调度实施和两端接入 | 已共用 Ink 交接与恢复，独立调度收益待评估 |
| InkPresenter 对照 | 系统预览已启用，同条件性能对照待测 |
| Delegated ink / Direct2D 实验 | 待执行 |
| 产品实机验收与性能结论 | RNW、WPF 及批注功能回归见[记录](evidence/20261213-sdk-inventory/acceptance.md)，尚无 P95 结论 |

## 外部技术参考

以下资料于 2026-12-08 查阅，作为技术选型输入。系统版本、接口和驱动行为在目标
设备上复核。

- [Ink-Canvas 普通/多点书写实现](https://github.com/WXRIW/Ink-Canvas/blob/master/Ink%20Canvas/MainWindow.xaml.cs#L1914)
  与 [WPF ink threading model](https://learn.microsoft.com/en-us/dotnet/desktop/wpf/advanced/the-ink-threading-model)。
- [InkDesktopHost](https://learn.microsoft.com/en-us/windows/win32/api/inkpresenterdesktop/nn-inkpresenterdesktop-iinkdesktophost)
  与 [custom drying](https://learn.microsoft.com/en-us/uwp/api/windows.ui.input.inking.inkpresenter.activatecustomdrying)。
- [CoreInkPresenterHost.RootVisual](https://learn.microsoft.com/en-us/uwp/api/windows.ui.input.inking.core.coreinkpresenterhost.rootvisual)。
- [DelegatedInkTrail API](https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nn-dcomp-idcompositiondelegatedinktrail)
  与 [Chromium 的 Win11 24H2 判断及实现](https://github.com/chromium/chromium/blob/main/ui/gl/delegated_ink_point_renderer_gpu.cc#L94)。
- [Direct2D Ink](https://learn.microsoft.com/en-us/windows/win32/api/d2d1_3/nn-d2d1_3-id2d1ink)。
- [交换链帧延迟](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_3/nf-dxgi1_3-idxgiswapchain2-setmaximumframelatency)、
  [WM_TIMER 优先级](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-timer)
  与 [Present 行为](https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-present)。
