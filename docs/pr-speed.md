# PR 渲染分流、Windows 编译复用和 Mac 并行验证

> 下文是历史测速及当时的路由。自动 PR 的 Mac 作业、Apple 调度和容量恢复控制器均已退役。当前 [CI 说明](../tools/ci/verification-guards.md) 已将 RN 宿主移至本地，Windows 通过安装头验证原生链接。

适用范围是 [PR 检查](pr-checks.md)。保留分类、每项执行证明和唯一的 `pr-gate`。正式发布、签名、主线全量回归和容量恢复控制器不变。本文的「类」指计划中的 `selected`，不是机器数。目标指需要在执行组内产生通过回执的 `targets`。

## 如何选择

- `tools/ci/render_routes.py` 按已核实源文件、私有头的直接引用、`canvas_runtime_render` 的库声明和实际 CTest 驱动分组。共同祖先、base、head、合并提交中的常规文件、构建声明和两份差异必须符合规则。新增、移除、移动、类型、构建图、平台宏、导出或未知包含关系变化均保留原范围。无法完整取差异时拒绝分类。混改按并集合并，策略修改仍受主线下限约束。
- 普通私有渲染实现保留 android、apple、headless、macos、rnw、web、windows。Web 在 Chrome 中验证 WebGL 丢失与恢复，Windows 有独立 WARP 回归与真实链接，Apple 默认保留三套 SDK，已证明的 CPU、帧计划与宿主输入按下文拆分，Android 两种 ABI 的 JNI 和模拟器加载均保留，安装后的 Headless 仍消费同一次 Web 构建。独立 WebGL、Metal 和 Android 表面继续按平台构建条件处理。公共头、ABI 和未知来源不能获得私有实现的缩减。
- 纯测试只要能确认是已注册的原地修改，就由一台托管 Mac 使用同一已安装 SDK 对应的本机构建目录编译驱动并执行 CTest。独立审查机分派不能替代 Mac 的目标回执。仅测试驱动追加 `-UNDEBUG`，生产库仍用 Release。按任务合并构建目标，校验 JUnit 精确集合，禁用、缺失、未执行或失败均不出具回执。
- CPU 精确核与协议、几何与擦除、帧与可见性、缓存、文字、Headless、GPU 恢复和画笔共八组 18 项。额外四项从真实树中读取 CTest 名称和驱动配对。缓存、几何、文字、画笔和 Headless 的相关改动追加已登记的合批、边界与对象连续段用例。删除旧登记仍要求执行，防止静默缺测。SkSL 另核对实际生成命令及材质。资源脚本还被 `verification/runtime_qualification/CMakeLists.txt` 调用，Linux 用全字节范围样本生成头并编译执行，验证字体原有接口。
- `runtime/interaction` 的 gesture_arbiter、multi_contact_coordinator、viewport_constraints 选 `gestures`，transform_session、transform_handle_drag、eraser_session 选 `transforms`。六个已登记驱动单改仅需 Linux，六个实现另加 Web。前两组共七项，与选区、历史、控制、路由的四项复用同一 Debug 图。未登记的普通 C++ 保留原消费者。

## 历史回放和边界

本节记录当轮的目标数量，新增的分套回执、最新回放与资源对照见下文「单机 Mac 的执行顺序和消费者选择」。

读回 [#264 首轮计划](https://github.com/Mostorm-Labs/axiom/actions/runs/52044300427/artifacts/17949991227) 的 base `6a552e31`、head `2c4a5a73`、合并 `e8c709fb`、树 `da4ef56e`。旧分类器对全差异重算的路径、原因、选择和目标与归档一致。之后 [#264](https://github.com/Mostorm-Labs/axiom/pull/264) 合入 `cd4aeb27`，树相同。核对过其 WebGL 条件不变，已同步 CMake 锚点。

| 输入 | 原类别 / 目标 | 新类别 / 目标 | 解释 |
| --- | --- | --- | --- |
| [#263](https://github.com/Mostorm-Labs/axiom/pull/263) 受测合并 `cf187060` | 20 / 14 | 20 / 26 | 执行器自改保留整套，额外测试旧树实际具备的渲染、交互、资源及原生链接 |
| #264 全部 27 个路径 | 15 / 0 | 15 / 19 | 新增源文件、驱动、生成参数、测试链接与编译选项同时变化。保留整套和 RNW 宿主，加入四个新登记目标 |
| #264 仅 18 个原地实现修改 | 15 / 0 | 7 / 13 | 删去 core、live、mcp、plugin、protocol_package、rn、skill、web_server 的独立派发，保留 Headless 内的安装启动检查 |
| 主线 21 个实现同时修改的模拟 | 15 / 0 | 7 / 17 | 原生链接替代完整 RNW，含已合入的四个新 G5 |
| 主线 4 个测试同时修改的模拟 | 15 / 0 | 1 / 6 | 仅 macos，复用两个既有驱动和四个新用例 |

下表为 `runtime/render/` 下逐文件单改的计划，旧规则每行都是 15 类零目标。「历史」从原合并只取该路径的真实差异。「当前」在合入后主线上给该路径追加一行注释模拟原地修改。两列均为类别数 / 目标数。模拟不代表历史作业实跑。

| 相对路径 | 归属 | 历史 | 当前 |
| --- | --- | --- | --- |
| `CMakeLists.txt` | render-build | 15 / 18 | 15 / 18 |
| `src/compact_contour_skia_path.hpp` | render-geometry | 7 / 7 | 7 / 11 |
| `src/erase_feedback_damage.hpp` | render-geometry | 7 / 7 | 7 / 11 |
| `src/navigation_mask_plan.inc` | render-geometry | 7 / 7 | 7 / 11 |
| `src/render_group_manager.cpp` | render-frame | 7 / 7 | 7 / 11 |
| `src/skia_brush_renderer.cpp` | render-brush | 7 / 8 | 7 / 12 |
| `src/skia_compact_material.cpp` | render-brush | 7 / 8 | 7 / 12 |
| `src/skia_dab_batch.hpp` | render-brush | 15 / 9 | 7 / 12 |
| `src/skia_erase_mask.hpp` | render-cache | 7 / 7 | 7 / 11 |
| `src/skia_headless_backend.cpp` | render-skia | 7 / 11 | 7 / 15 |
| `src/skia_ink_layers.cpp` | render-cache | 7 / 7 | 7 / 11 |
| `src/skia_lru.hpp` | render-cache | 15 / 8 | 7 / 11 |
| `src/skia_mask_history.hpp` | render-cache | 7 / 7 | 7 / 11 |
| `src/skia_navigation_tiles.cpp` | render-cache | 7 / 7 | 7 / 11 |
| `src/skia_object_runs.cpp` | render-skia | 15 / 12 | 7 / 15 |
| `src/skia_prepared_geometry.cpp` | render-geometry | 7 / 7 | 7 / 11 |
| `src/skia_render_cache.cpp` | render-cache | 7 / 7 | 7 / 11 |
| `src/skia_render_cache_internal.hpp` | render-cache | 7 / 7 | 7 / 11 |
| `src/skia_renderer.cpp` | render-skia | 7 / 11 | 7 / 15 |
| `src/skia_scene_renderer.cpp` | render-skia | 7 / 11 | 7 / 15 |
| `src/skia_text_resources.cpp` | render-text | 7 / 6 | 7 / 10 |
| `src/transient_display_state.hpp` | render-cache | 7 / 7 | 7 / 11 |
| `tests/headless_canvas_demo_test.cpp` | render-test | 1 / 1 | 1 / 5 |
| `tests/render_cache_test.cpp` | render-test | 1 / 1 | 1 / 5 |
| `tests/skia_batch_test.cpp` | render-test | 15 / 3 | 1 / 1 |
| `tests/skia_object_run_test.cpp` | render-test | 15 / 3 | 1 / 1 |
| `tools/embed_binary.py` | render-resources | 15 / 10 | 15 / 14 |
#264 原样单改有 20 条缩减，主线模拟有 25 条缩减。五个新增路径在原样单改中缺少构建声明或直接引用。当前仍保留宽范围的两条是 CMake 和资源生成器。整组模拟仍为 15 类、19 目标。

可用两个隔离的对象库与临时索引分别运行旧基线及当前受信的 `tools.ci.impact.compare`。整组参数为合并第一父、第二父、合并、事件路径数。单改用 `git read-tree` 读取第一父，用 `git ls-tree` 取第二父单个文件的模式和对象，`git update-index --cacheinfo` 写入临时索引，再用 `git write-tree` 和两次 `git commit-tree` 产生单改提交及有序双亲合并。当前模拟用 `git hash-object -w --stdin` 生成带注释的文件对象，其他步骤相同。仅在临时对象库写入，不运行样本代码。另用两版规则重放 `tools/ci/policy/history.tsv` 的 31 组真实双亲，入选类别和目标集合均保持原值。

## Windows 关键路径

GitHub Jobs API 给出作业和步骤的整秒时间。取两个首轮成功的 Windows 作业，按 `created_at → started_at` 计排队，按 `started_at → completed_at` 计执行。Ninja 区间从日志首条进度行到末条，包含扫描和链接，不等同于各编译单元的 CPU 时间。

| 区间，秒 | [#263 作业](https://github.com/Mostorm-Labs/axiom/actions/runs/52036602491/job/160895806565) | [#264 作业](https://github.com/Mostorm-Labs/axiom/actions/runs/52044300427/job/160920248335) |
| --- | ---: | ---: |
| 排队，另计 | 16 | 2 |
| 开机、检出、Python、age 与 Node | 25 | 25 |
| 安装 MSVC 14.51 / 激活 | 277 / 2 | 285 / 2 |
| pip / 隔离测试 | 23 / 10 | 10 / 8 |
| SDK 共享准备、构建、测试与打包 | 1025 | 771 |
| 其中到首条 Ninja 输出 | 约 35 | 约 27 |
| 其中 Ninja 首末进度 | 816.68，610 条 | 605.49，612 条 |
| 其中末条至 CTest 完成 | 约 87 | 约 67 |
| 其中后续安装、包及外部消费 | 约 87 | 约 71 |
| 暂存 RNW / 完整宿主 | 26 / 279 | 21 / 269 |
| 证据、清理与步骤间隔 | 9 | 5 |
| 作业执行合计 | 1676 | 1396 |

- `tools/ci/windows_warm.py` 枚举 VS 注册实例，在隔离子进程激活 vcvars64，要求 14.51 系列、x64 主机和目标、SDK 与 UCRT 10.0.26100.0。检查头库目录、cl/link 路径、MSBuild、实际 x64 编译链接和编译器版本。缺失时由安装器补齐最新注册实例，再次探测，失败即阻断。锁定的 Skia、pip 与 core/Semantic 准备与工具链探测或安装交叠，之后做离线复核。
- PR 专用 `windows_pch.cmake` 仅在当前检出的原生 Release 构建图启用。每个库自行预编译共同使用的标准头，CMake 和 Ninja 记录编译器、命令、标志、宏、头依赖和生成边。生成文件与单独编译选项分开处理。不在作业间传递对象或 PCH，无 PR 写入的持久编译缓存，发布不读这些产物。真实 Windows 图必须有 /MT、/Yu 和非空 PCH。独立小图验证冷构建、暖构建零工作、头变更和宏变更后重建与新结果。
- `native-link` 仍构建两个 Windows SDK 消费者共用的同一原生图，核对安装清单、版本、提交、文件摘要。探针从实际 RNW 两个头提取 13 个导入，用安装头和导入库编译链接 x64 EXE，查 DLL 导入表，调用安装 DLL 走无效参数和有效初始化。WARP 仍是独立前置。仅有已证实内部实现时，可免宿主暂存和编译。RNW、规范、ABI、Windows 公共头、独立宿主消费者或未知路径混入时仍执行完整安装、代码生成、自动链接、MSBuild 和产物校验。两种范围的回执不可互换。
- 历史安装开销只在探测命中时才有机会免去。完整宿主两段共 305 / 290 秒，只是可替代步骤的历史上限，需扣除链接探针等新增成本。两个历史完整 PR 都仍需宿主。MSVC 冷构建的速度及安装命中率待实测。

## Web 与 Mac 的汇合点

Linux 分类后 Web SDK 与已有独立原生工作的托管 Mac 并行。Mac 先完成所需的原生安装，两张 iOS 图和 Headless 同选时也先完成设备图。首次安装 Web 前汇合，之后已验证的消费者可与剩余 iOS 构建并行。纯 Web 不申请 Mac。纯安装启动验证和单独 MCP 等待 Web 成功后按输出 ID 下载。组合路径只执行一次安装启动回归。受信图同时要求 SDK、托管 Mac 及全部选择项成功。

`web_handoff.py` 只在下载步骤使用只读令牌，重定向不转发令牌。每 15 秒核对一次，最长 900 秒，步骤另有限时。要求同一正式工作流、运行、PR head、生产轮次、受测合并和树、唯一成功生产作业、唯一未过期制品、ID、大小、外层 SHA-256 和唯一内层 SDK ZIP 摘要。工作流总状态可能为 `queued` 或 `in_progress`，均要求结论为空，且同轮唯一的托管 Mac 已在当前运行器上执行，未结束也无结论。等待时固定 Mac、运行器和 Web 作业 ID。下载前后用只读权限复核 PR 的 head 和 merge 引用、同轮作业、制品清单及工作流状态。其他作业仍在运行不能替代本机证据。上游失败、超时、截断、歧义、旧树、包损坏或已有目的目录均阻断。门禁独立比对两端制品身份、分类树及已有安装回执。

保持原容量控制器的作业名与两次恢复预算。正常只接受当前轮次。定向恢复会将成功的 Web 作业复制到新尝试，分配新 ID 和创建时间。只在原 Mac 未分配、零步且容量取消形态匹配，复制条目完成早于创建、执行器、起止及步骤完全相同，且没有新生产者时，才沿同一运行追溯原生产尝试。真实重新构建后必须用新件。是否允许发起恢复仍由既有控制器核对基线、注解和失败集合。

- [#263 正式运行](https://github.com/Mostorm-Labs/axiom/actions/runs/52036602491) 总耗时 1773 秒。Web 排队 2 秒、执行 421 秒，Mac 排队 3 秒、执行 1226 秒。Windows 比 Mac 晚 40 秒结束，之后门禁排队 4 秒、执行 9 秒。原生三段共 643 秒，理论最多重叠约 421 秒，仅提前 Mac 不会缩短当时的 Windows 关键路径。
- [#264 首轮](https://github.com/Mostorm-Labs/axiom/actions/runs/52044300427/attempts/1) Web 排队 3 秒、执行 468 秒。Mac 零步未接单，902 秒后取消。Android 模拟器作业持续 1167 秒，决定首轮门禁启动时间。[第二轮 Mac](https://github.com/Mostorm-Labs/axiom/actions/runs/52044300427/job/160929531950) 排队 605 秒、执行 897 秒，原生三段共 653 秒。只在有容量且耗时可比时，原生与 Web 才可能重叠约 468 秒。恢复轮复用首轮 Web，无第二次构建。
- 以上是旧运行和重叠上限。新增加的真实渲染测试、资源探针、排队和机器差异均会改变最终耗时，须以新正式运行的门禁完成时间复核。

## Apple 组合验证

### 开发者如何查计划

`tools/ci/apple_targets.py` 记录目标与消费关系。`targets.py` 检查共同祖先、原分支、基线和合并提交中的常规文件及构建声明。`impact.py` 按文件取并集，叠加受信计划后输出 `apple_targets`。单项变更的例子如下，表中仅列 Apple 部分，其他平台仍按原依赖选取。

| 输入或消费者 | 桌面 | 设备 | 模拟器 | G0 适配器 | 依据和额外验证 |
|---|---|---|---|---|---|
| 仅 `verification/sdk_controller/apple_host_test.mm` | 是 | — | — | — | `sdk/native/CMakeLists.txt` 限定 AppKit 目标，运行 SDKAppleHost |
| 仅 `demos/react-native/hosts/macos/macos/AxiomSdkConsumer/AppDelegate.swift` | 是 | — | — | — | 固定 Xcode 工程，RN macOS 宿主 |
| Headless 或 CLI | 是 | — | — | — | Headless 还需同轮 Web 安装与回执。CLI 保留 Windows，桌面部分复用 SDK 的独立签名副本 |
| iOS 宿主已登记的本地源或启动画面 | — | 是 | 是 | — | `AxiomDemoGlass.mm` 等在工程内。RN 通过 `native_package.py` 将两份安装组为 XCFramework，再编译模拟器宿主 |
| `cmake/ios.toolchain.cmake` 的受限字面设置 | — | 是 | — | — | 检查 CMakePresets、工具链语句与最终 Mach-O |
| `cmake/ios-simulator.toolchain.cmake` 的受限字面设置 | — | — | 是 | — | 限于固定平台、架构、最低系统版本的字面配置，新增指令走完整范围 |
| `verification/native/platform/apple` 已登记的四份源或测试 | — | — | — | 是 | G0 独立工程生成 iPhone 与 iPadOS 逻辑证据。实查 Ninja 图含五个翻译单元，没有产品 Metal、CPU 内核和 RN UI |
| 已登记的私有 CPU 内核和帧计划普通修改 | 是 | 是 | — | — | `apple-runtime` 核对两个 Metal 对象，仍编译 SDKAppleHost，并保留相应渲染测试 |
| 共享 Metal、原生 ABI、共享构建图或未知输入 | 是 | 是 | 是 | 是 | 设备与模拟器分别编译。Metal 运行 SDKAppleHost，ABI 验证符号与消费者，其他任务按变更并入 |

此处的 iOS 是交叉编译。未声明真机执行。未登记的共享普通 C++ 修改保留原检查，只有可核实的就地实现修改才可沿用旧的免模拟器范围。新增、删除、移动、权限、跨平台条件、公共接口和构建声明变化保留或扩大检查，差异不完整时拒绝生成计划。修改策略和执行器时在受信基线强制范围之上取并集。单独的 iOS 设备变更混入 macOS AppDelegate 时两者各构建一次，再混入 Metal 时还要加入模拟器与 G0。

`pr-mac.yml` 只申请一次托管 Mac。安装 Web 的步骤仍验证同轮制品。每份原生 SDK 都必须有对应平台的安装、文件摘要、合并提交、树、运行、尝试和唯一上传编号。G0 的参考工作区与证据独立。`apple` 矩阵按实选 iOS 切片展开，`apple_adapter` 仅在需要时汇总。未选项必须跳过，选中项必须真实成功。门禁同时核对受测树、目标集合、上传编号、每一步的 outcome 与汇总结果，拒绝早于本次分类的组合回执。受审单项路径只接受原控制器能完整表达的组合，容量恢复和正式发布工作流不变。

### 同机慢测对照

[原托管 Mac 作业](https://github.com/Mostorm-Labs/axiom/actions/runs/52051017189/job/160942274316) 排队 5 分 04 秒，执行 29 分 35 秒。桌面、设备、模拟器依次执行 5 分 26 秒、4 分 50 秒、4 分 34 秒，均为 252 条 Ninja 操作。目标测试步骤 9 分 34 秒，其中 G5RenderCache 165.25 秒、InkV2RetinaPreview 66.22 秒。原日志无 PCH 或编译任务缓存记录。原作业为 Xcode 16.4。

以下是另一台本地 arm64 Mac 的同机对照。使用 Xcode 26.3、同一锁定依赖、Release、CMake 3.30.5、Ninja 和 PR 的 `render_checks.cmake`，基线为 `90da6374`。连续运行原版三次，替换两个测试文件与对应 CPU 合成实现后再连续运行三次。两组均使用原始 SDK 配置，计时不含编译。对照仅说明本机差异。

| CTest | 原三次，秒 | 改后三次，秒 | 中位数变化 |
|---|---|---|---|
| G5RenderCache | 90.55 / 97.20 / 88.11 | 30.25 / 30.17 / 30.37 | 90.55 → 30.25，降低 66.6% |
| InkV2RetinaPreview | 40.04 / 36.59 / 34.86 | 5.47 / 5.13 / 5.19 | 36.59 → 5.19，降低 85.8% |

- 临时分段计时定位到 `checkCapacityBoundedEraseDamage` 约 83.63 秒。Apple 原生按仿射开关和两种缓存预算分四组并发，每组各有渲染器、表面和完整重绘对照。九种笔刷与版本组合、16 个笔画、每笔 129 个点、连续 12 步擦除、取消、顺序变化、失败恢复和最终校验都保留。子任务异常通过 `future.get()` 回传。临时反例只改一个工作线程中第 950 帧的一个字节，原逐像素断言失败。
- Retina 中水彩约 31.78 秒，采样集中在 CPU 对整幅画布执行水彩材质噪声。仅对可直接访问的 RGBA 8888、受限无纵向平移的缩放及 v3 水彩，将最终着色限制在真实非黑覆盖所在的行带，两侧各保留两行。其余格式、变换和 GPU 路径保持整幅合成。临时探针逐帧读回三种笔刷各 80 次追加与 3 次多触点合成，共 249 帧 2000×1300 RGBA 数据，前后逐字节一致。保留工作量、32 MiB、空提交等断言，并增加实际笔画、各触点与空白区域检查。将计数临时改为 1921 会触发原 1920 上限。两个临时反例和读回工具只在隔离副本运行。
- 修改 `ink_v2_work_test.cpp` 还验证同一驱动的 InkV2Work。与材质测试重叠的 Retina 只执行一次。

### 编译与复用边界

原 Ninja 日志中 semantic、render、editor 分别累计约 91、77、71 个编译秒，含并行重叠。仅在 `pr-mac.yml` 的非发布 SDK 验证中，`apple_pr.cmake` 为这三个库及 scene、interaction、composition、ink 生成目标私有的标准库 PCH。跳过生成源和使用独立设置的文件，不跨语言或库共享。每个平台实查 7 份 PCH，176 条编译命令使用了 PCH。后续打开 BUILD_TESTING 继续复用同一 SDK 的构建目录，保持测试驱动的断言设置。

每个 SDK 均从新目录启动。Xcode、Clang 可执行文件内容和版本、SDK 路径与构建号、arm64 目标三元组、最低系统和 Release 配置参与命名。Apple Clang 的依赖扫描还纳入实际源文件、间接包含、PCH 与编译参数。每套编译前用小程序验证首次未命中、删除输出后重新命中且字节相同，以及依赖、源码和选项变化后均不命中。探针不支持时执行无 CAS 的冷编译。真实构建或证据失败直接失败。不会从远端恢复或向后续任务上传编译缓存。PR、其他运行、主线和发布均不能导入本轮存储。脚本核对安装框架的 Mach-O 平台、架构和最低系统版本。设备和模拟器即使都是 arm64 也不能相互替代。

本机使用锁定的离线依赖与六路 Ninja，以下时间包含本机其他工作带来的争用，尤其是模拟器。冷启动计到安装、平台证据校验完成。热重建只计临时目录中清除 `axiom_native` 产物后重建该目标，含所有未使用缓存的命令和链接，不含重新安装。二者口径不同。普通 PR 不主动清理或重复构建来制造命中。

| SDK | 冷构建秒 | 清产物后重建秒 | 实际编译命中 / 未命中 | 摘要相同的运行时 C++ 对象 |
|---|---:|---:|---:|---:|
| macOS | 70.73 | 15.92 | 208 / 0 | 192 / 192 |
| iPhoneOS | 77.37 | 16.34 | 208 / 0 | 192 / 192 |
| iPhoneSimulator | 115.87 | 21.15 | 208 / 0 | 192 / 192 |

- 每个 SDK 都先验证不改输入时 Ninja 没有工作，计为零命中。然后只在临时工程清理该目标，按 `-Rcompile-job-cache-hit` 统计真实编译器重用。首次全冷构建不预支热重建收益。本机最初的桌面 SDK 编译和链接约 68.49 秒，加 PCH 和空缓存后约 68.50 秒，未观察到可靠的首次构建提速。常规收益主要来自按需省去整套无关 SDK、测试提速及同机后续复用。
- 实际 macOS 工程分别改变 `frame_plan.cpp`、`frame_plan.hpp` 和 Release 宏。每次分别产生 1、1、2 次未命中，恢复后分别有 1、1、2 次命中且对象摘要恢复。三份框架按三种平台互验，只有各自的预期平台通过。桌面安装之后复用构建图执行 32 个 CTest，含两项慢测、InkV2Work、原生 ABI 和渲染驱动，全部通过。SDKAppleHost 在这组中只编译。
- 每套工程生成的 36 个 Protobuf 源和头及 15 个 SkSL 头摘要逐一相同。每套 16 条对应生成命令合计不足一秒，继续按各自 Ninja 依赖单独生成，避免平台间等待和额外传输。
- [#265 的正式计划](https://github.com/Mostorm-Labs/axiom/actions/runs/52051017189) 包含 20 类、30 项、6 组。按合入提交 `90da6374` 的双亲及相同树回放，类别、目标、分组及 Apple 完整组合均一致。31 个冻结样本的原范围和原目标均通过回放。#263、#264 在当前策略回放时也仍需完整 Apple 组合。上面的单项和混合输入来自临时 Git 合并及工作流条件模拟，只有新规则成为受信基线后普通改动才适用。托管机的 Xcode、可用编译器功能、排队、实际 PR 关键路径以当轮日志为准。

### Apple 复验与回退

运行 `python3 -m unittest tools.ci.test_apple_targets tools.ci.test_apple_build tools.ci.test_pr_gate` 和 `node --test .github/routing/apple-result.test.cjs`。编译器实测需要 Mac 和三套 SDK。用 `python3 tools/ci/impact.py --replay` 复查冻结样本。对照原生构建的 `apple` 字段、实际 Ninja 命令及 Mach-O，区分 PCH 消费数与 CAS 命中数。检查 `pr-plan` 和门禁的已选目标，特别是 iOS 矩阵、适配器及同轮 Web 交接。

分流问题可把 `tools/ci/policy/targets.json` 中对应的 `apple-host`、`ios-toolchain`、`apple-reference`、`rn-ios`、`rn-macos`、`ink-work` 或 `render` 调回 legacy。全局回退使用原有 mode。工具链问题可先关闭 `apple_build.graph` 的 CAS 选项，保留 PCH 和实际 SDK 构建。如需回退整个编译改动，应同步恢复验证入口、构建文件、证据校验和合同测试，保留各平台必测结果。渲染和慢测优化可独立回退。所有回退仍经 PR 和受信下限验证。

## 单机 Mac 的执行顺序和消费者选择

当时的托管作业 的 Apple SDK 编译仍只申请一次 `macos-15`。Linux 分工和已审核的独立代理继续遵循[当前路由](../tools/ci/pr-routing.md)。同轮 Web 交接、Mac 汇总、每个已选目标和唯一的 `pr-gate` 都要成功。发布工作流、签名权限、完整回归与容量恢复策略沿用原设置。

1. 有桌面消费者时只构建一次 macOS。Headless 和 CLI 复用一份核验后临时签名的副本，原件和每个平台的安装目录保持独立。只有 CLI 时不安装 Web。
2. 每次只调度分类器已选的 SDK。有 Headless 且两个 iOS 目标都入选时，先将 macOS 与真机 SDK 配成一组。两者成功后才签桌面副本、核对真机证明并交接 Web。只有一个 iOS 目标时留给已安装的 Node 测试。没有 Headless 时，优先将 macOS 与真机配对，真机未选时可与模拟器配对。只选两个 iOS 目标时可直接配对。单目标照常独立执行。
3. 成组构建时只有一个进程检出锁定的三份 core 源码，另一个进程准备平台依赖。每张图开工前都必须完成自己的输入准备，再离线复核 Semantic 和 Skia。临时目录、构建树、安装目录、PCH、作业内编译存储和证据文件逐 SDK 隔离。子任务限时 90 分钟。失败或超时会停止该链后续任务，独立链保留诊断，取消立即停止所有链。退出前回收受管进程组，包括 Ninja 单独启动的编译命令。失败、超时和取消都不产生成功组合回执。
4. Linux 生产者执行可移植的安装与服务检查。Mac 安装同轮 Web 后核对 Linux 的凭据和安装凭据完全一致，再构建 MCP。调度器核验本轮签名副本、安装后的每个 Web 文件、制品清单和工程样本。此时至多一张 iOS 图与一组 Node 原生测试重叠。测试使用独立目录和回环临时端口。Mac 保留 W5 实时浏览器和跨端原生验证，CLI、原生渲染测试和独立检出的 Apple 参考工程仍按原条件执行。
5. 桌面配对时，工作流传递两份原生证据文件的组合摘要。后续步骤按运行、尝试、合并提交、树和平台重读原件，核对安装目录的每个文件。只有这份证明匹配，才从余下任务里移除已经完成的 iOS 目标。每个 SDK 仍须上传自己的证据。`mac-schedule.json` 绑定输入、各 iOS 摘要和分文件通过数。TAP 必须无失败、跳过、取消和待办。CLI 和浏览器任务结束后再次核对。唯一的 `pr-gate` 继续核对所选工作、平台上传 ID 和每个目标。

6. 上传失败仍允许独立测试收集结果。因前置失败无法汇合时，诊断只构建尚未启动的已选 iOS 切片。每次启动前在工作目录独占创建标记，防止失败或已完成的图被再次派发。标记不能证明通过，也不能替代独立证据、上传和组合回执。

### 一台 Mac 上的编译预算

[GitHub 的运行器规格](https://docs.github.com/en/actions/reference/runners/github-hosted-runners#standard-github-hosted-runners-for-public-repositories)列出标准 `macos-15` arm64 为 3 核、7 GB。实际调度读取本机逻辑核数、物理内存字节数和系统压力。首次准备前和共享依赖就绪后各判一次，压力非正常、读数缺失、预算不足或两次结果不一致时走原有单图顺序。只有准备成功才做第二次判定，子任务失败直接中止。

- `staged` 适用于至少 3 核、7 GB 且压力正常的标准机。首套 SDK 解析锁定依赖与 core 检出同时进行。两项都成功后，首套 SDK 离线构建，同时准备另一套 SDK 的 Semantic 和 Skia。后者只读取已验证的共享主机工具，使用自己平台的运行时与 Skia 安装目录，不写入 core。两项汇合后才配置下一张图。每次只有一个 Ninja 保留原来的 6 槽上限。
- `dual` 只在明确选择 `MAC_EXECUTION: dual-sdk` 且至少 10 核、16 GiB 时启用。core 检出与两套平台依赖准备同时进行，两套平台依赖依次准备。汇合后两图各自最多同时执行 4 条编译和链接命令。每张图使用独立的 Ninja 池。
- 后续的单图与 Node 组合保留原预算。压力正常且至少 8 核、14 GiB 时至多 6 个编译和 3 个 Node 文件，至少 3 核、7 GiB 时为 min(4, 核数减 1) 和 2，其余逐组执行。这项既有判断使用 GiB，和输入准备的十进制 GB 分开计算。

实际工作流 `pr-mac.yml` 默认使用 `MAC_EXECUTION: single-sdk`，三套 SDK 依次编译，仍按原预算允许单张 iOS 图与 Headless 重叠。交接实测同预算 4+4 慢 3.12%，本地分阶段 162.145 秒，串行 156.641 秒。没有标准 3 核、7 GB 托管机提速证据。仅在受审工作流显式选择 `auto` 才尝试分阶段，选择 `dual-sdk` 才尝试双图并按预算降至分阶段或单图。回退到 `serial` 可关闭两种重叠，保留所有目标、证据和门禁。

常规 PR 复核时查看同一条托管 Mac 作业日志里的 `Apple SDKs` 容量与调度、各个 `Mac starting` 和 `Mac completed` 时间、`Ninja compile/link peak` 和 `sampled process-tree peak MiB`。峰值槽位来自各自新图的 Ninja 编译与链接时间区间。RSS 约每 3 秒按进程树求和，可能重复计算共享页或错过瞬时峰值，只供观察。摘要列出包含准备的墙钟与各任务秒数。重叠区间只计一次。排队用作业创建到接单单列，缓存观察以实际编译日志为准。最终仍核验平台、SDK、安装文件、同轮 Web 与各目标凭证。

### SDK 冷构建的初始观察（总槽位不同）

本地 arm64 Mac 为 10 逻辑核、16 GiB，使用 Xcode 26.3、CMake 3.30.5、Ninja 1.11.1。以 `c0b5d08e` 加同一份 PR 限流池为输入，两边使用相同路径、Release 配置和锁定依赖，逐次新建三套构建目录、PCH、作业存储和安装目录。串行组每图至多 6 个槽位，双图组前两图各 4 个，汇合后的模拟器仍为 6 个。每轮均含配置、编译、安装和核验。依赖已就绪，不含网络、Node、Web 等待、签名和排队。

下表按实际执行顺序列出，时间单位为秒。首批指 macOS 与真机 SDK。CPU 秒来自子进程用户态与系统态之和。峰值 RSS 每约 0.55 秒按整棵进程树采样求和，可能重复计入共享页。首轮按组采样遗漏 Ninja 派生的编译进程，因此弃用其 RSS。

| 顺序 | 首批墙钟 | 双图重叠 | 三套墙钟 | CPU 秒 | 峰值 RSS（MiB） |
| --- | ---: | ---: | ---: | ---: | ---: |
| 串行 1 | 129.01 | 0 | 198.47 | 1070.3 | — |
| 双图 1 | 120.40 | 120.40 | 192.30 | 1312.9 | — |
| 双图 2 | 118.33 | 117.72 | 191.34 | 1311.6 | 4309 |
| 串行 2 | 151.89 | 0 | 235.33 | 1244.3 | 3156 |
| 串行 3 | 180.45 | 0 | 281.60 | 1399.3 | 3083 |
| 双图 3 | 161.49 | 160.20 | 273.43 | 1625.7 | 3919 |

三组观察到的墙钟差为 6.17、43.98、8.17 秒。首批总上限从 6 增至 8，CPU 秒和内存峰值也增加，不能把这个差值归因于两张图重叠。机器负载有波动，第三组还与低优先级的 CI 验证共享机器。系统交换空间占用均为 698.56 MiB，累计换入约 0.1 MiB、换出为零。每轮每图都执行 259 条 Ninja 动作，实际编译和链接并发峰值为 6/6/6 或 4/4/6。每平台 7 个 PCH，176 处使用，实际产品编译均为冷构建。三套共 64 个安装文件路径的 SHA-256 逐一一致。模式、符号链接、Mach-O 平台、架构、最低部署版本、导出符号与动态依赖也一致。

另测仅首批两套 SDK，每图改为 3 个槽位，与原单图的总上限 6 持平。两次耗时为 198.43 和 162.73 秒，进程树峰值 RSS 为 3735 和 3563 MiB。该组没有显示稳定收益，低资源机器保留单图次序。

### 标准托管机的证据和同预算复验

[#268 的托管作业](https://github.com/Mostorm-Labs/axiom/actions/runs/52064756006/job/160986089906)排队 370 秒，执行 1,707 秒。三张图分别以 `--parallel 6` 完成 259 条命令，编译区间为 254.73、230.13、240.11 秒。每图在解析锁定依赖时检出三份相同的 core 源码。[#271 的这次运行](https://github.com/Mostorm-Labs/axiom/actions/runs/52070390065/job/161003895488)在取消前完成 macOS 和真机两图，编译分别为 196.78、203.81 秒，同样每图 6 槽上限和三次检出。上述日志没有实际并发峰值或内存读数。未接单的作业没有可比较的编译时间。

同预算复验只比较 macOS 和真机两个目标。每组使用同一输入、锁定依赖和构建选项，按 A、B、B、A 顺序在新目录冷编。3 槽和 8 槽由本地临时计时程序指定。3 槽限流仍运行在本地 10 核、16 GiB 的 Mac 上，没有模拟 7 GB 的物理内存、芯片速度或网络条件。测试期间有其他负载。

- 总上限 3 时，顺序两图用时 277.68、215.20 秒。同时开始两份配置、依次重编译用时 316.29、270.52 秒。实际配置只重叠约 0.94 秒。峰值 3，RSS 约 1,876 至 1,923 MiB，未观测到交换增量。编译波动大，不采用同时配置两图。
- 总上限 8 时，单图顺序是 154.16、155.28 秒，4+4 双图是 159.96、159.14 秒。双图的两段 Ninja 重叠 156.53、155.44 秒。平均墙钟从 154.72 增至 159.55 秒，平均 CPU 秒从 1,065.55 增至 1,108.00。两组进程树峰值 RSS 均在 4,000 MiB 以下，未观测到交换增量。4+4 两次都慢，只保留显式启用。
- 两档共八轮，每图均执行 259 条 Ninja 动作，7 个 PCH、176 处使用。每轮两图记录 416 次编译未命中，产品命中为零。共 43 个安装文件的 SHA-256、模式、链接、Mach-O 平台和架构、部署下限、导出、动态依赖一致。
- 仅测正式依赖入口至配置前，重复检出的原顺序是 19.31、20.92 秒。共享一次检出后，顺序准备是 9.42、13.51 秒，分阶段准备是 13.33、10.55 秒。固定三份 core 提交，真实执行 Git fetch，已安装的 Semantic 和 Skia 都按锁定版本复核。检出操作从六次降至三次，纯重叠的独立净收益仍有网络和机器负载干扰。

最后在保存的 #274 整合预览 `3190cb3d` 上接入该调度。两种模式都使用原构建入口的 6 槽，峰值均为 6。仅模拟 3 核、7 GiB、正常压力的分流输入和非发布 PR 身份。每轮从锁定压缩包重新物化 Semantic，复核已安装的 Skia，分别实编并核验两图。以下时间为秒，图外含检出、解析、探测、配置、安装、进程管理和回执重读。

| 顺序 | 调度墙钟 | 两段 Ninja | 图外 | 子进程 CPU 秒 | RSS 峰值 MiB | core 检出 |
|---|---:|---:|---:|---:|---:|---:|
| 原顺序 1 | 264.50 | 243.30 | 21.20 | 1146.9 | 3029 | 6 |
| 分阶段 1 | 192.91 | 177.04 | 15.87 | 934.4 | 3101 | 3 |
| 分阶段 2 | 235.80 | 216.48 | 19.32 | 995.8 | 3173 | 3 |
| 原顺序 2 | 194.13 | 162.57 | 31.56 | 908.4 | 3091 | 6 |

四轮产品命中为零、每轮 416 次未命中，交换计数未增加，43 个安装文件及平台验证一致。首套准备与 core 重叠约 0.79、0.77 秒，第二套准备与首套 SDK 分别重叠约 0.69 秒。图外平均从 26.38 降至 17.60 秒，包含少做一次共享检出和网络波动。实际调度墙钟一轮缩短 71.59 秒、另一轮延长 41.67 秒，编译时间波动比图外差值大。CPU 和 RSS 采样另包含本地对照脚本及产物比对。

排队、跨轮缓存、RN 范围变动均未计入。上述时差不累加，托管机上的实际收益仍需以常规 PR 的本轮日志、Web 交接与全部独立证据核实。

### 按消费者回放

旧版 `headless` 隐含 21 项原生测试。新版将 W5 控制器、所有者、网关、权限、服务和 W6 工程、原生往返、写入、恢复逐套记录，另跑 W5 真实 Chrome 交接。W6 原入口仍载入写入与恢复的六项原断言。PR 真实加载安装的框架，核对 `readBuildInfo()` 与打开及重开后的 Web 修订、版本、API 和工作树状态。没有发布清单的 PR 不产生替代的发布清单。

下表是合入后基线的单文件内部编辑模拟。数字只计原生 Node 测试，不含浏览器、CLI、包级或平台测试。同一目标在混改时合并一次。

| 输入 | 原生测试，旧 → 新 | 另需的验证 |
| --- | --- | --- |
| `runtime/render/src/frame_plan.cpp` | 21 → 15 | 保留截图、像素重开、两端交接、WebGL、Windows 原生链接、Android 和 Apple 图形路径 |
| `packages/axiom-mcp/headless/agent.mjs` | 21 → 4 | 网关、多板、进程重启、导入工程，另跑 MCP、W5 浏览器与托管 Web 交还后重连，不编译 CLI |
| 上述两文件混改 | 21 → 16 | 合并两边消费者和平台要求 |
| `packages/axiom-mcp/headless/managed-web/app.mjs`、`tools/axiom-cli/project.mjs` 各自修改 | 21 → 16 | 写入、冲突与恢复、工程 Node、实际 CLI、托管 Chrome 和断连保护。没有通用 Demo 导入改动时不重复跑通用往返 |
| `packages/axiom-mcp/headless/service.mjs` | 21 → 18 | 同时覆盖会话与托管工程路径 |
| `demos/web/serve.py` | 21 → 3 | 已安装 Web 的 Darwin 启动、真实浏览器和控制器 |
| `tools/axiom-cli/main.cpp` | 0 → 0 | Mac 的真实 CLI 编译和 23 项 CTest，含命令合同与向量，保留 Windows。当前树没有额外 W11 目录 |
| `sdk/web/pointer_input.mjs` | 0 → 0 | 只走现有 Web 及包消费者 |
| `sdk/web/axiom.mjs`、`sdk/native/include/axiom/native.h`、`sdk/native/node/controller.mjs` | 分别为 0、21、21 → 各 21 | 公共接口和共享控制器保留全部安装件、托管工程、CLI、浏览器与 Demo 往返 |

`managed-session` 和 `managed-web` 都需要真实的管理页面。后者要求 `project-cli`，覆盖安装的 CLI 检查分支。`project-roundtrip` 还要验证浏览器导入和 Demo。三者同选时管理页面只跑一次。服务、工程、所有者和会话的入口分别见 `packages/axiom-mcp/headless/service.mjs`、`tools/axiom-cli/project.mjs`、`verification/w6-project`、`packages/axiom-mcp/test`。私有分流只对已登记的普通修改启用。增删、改名、权限变化、策略自改和未知输入保留原 Headless 下限，输入被截断则阻断。共用接口和导入、协议、清单等未能证明局部的变化维持宽范围。

### 构建边界的重复工作

`verification/native/platform/tests/check_build_boundary.py` 的 `axiom_verification_build_boundary` 先扫描禁止的头文件依赖，再分别配置验证开启与关闭的独立 Ninja 图。保留两次目标存在性检查、两次 `canvas_runtime_scene` 构建和两次产品依赖查询。一次冷测两图各 74 个动作，其中 71 个是编译，两次配置 0.76、0.56 秒，两图总计 23.63 秒。只改变编译目录就使编译器缓存零命中，耗时 26.80 秒。

仅 PR 的 Mac 适配器设置 `AXIOM_PR_BOUNDARY_CACHE=1`。在同一次检查的私有临时目录内销毁首张图再按同一路径配置第二张图，保留的只有本次编译缓存。优先用已通过探针的 Apple Clang CAS。较老的 Apple Clang 在探针不可用时，`tools/ci/boundary_compile.py` 只接受指定 scene、text 和 semantic 普通 macOS arm64 编译。第二次仍运行 Clang 预处理并新建依赖文件，比较工具链、SDK、环境、工作目录、完整命令、预处理输出、依赖表和项目输入内容，复核对象摘要。未知参数、宏定义、诊断、缺件、损坏或输入漂移均走真实编译。不跨作业、平台或信任边界传递缓存。`--keep-build` 保留原有双目录冷构建。适配器日志必须同时出现边界用例与两段计时。

### 样本、观测与限制

- [#265 的 Mac](https://github.com/Mostorm-Labs/axiom/actions/runs/52051017189/job/160942274316) 排队 304 秒，执行 1775 秒，三平台分别 326、290、274 秒，Headless 138 秒，目标步骤 574 秒，适配器 111 秒，含边界 98.77 秒。
- 本轮使用 [#268 合入前的正式 Mac 作业](https://github.com/Mostorm-Labs/axiom/actions/runs/52064756006/job/160986089906) 作基准。按创建到接单计，等待 6 分 10 秒。按开始到结束计，执行 28 分 27 秒。[整轮 verify](https://github.com/Mostorm-Labs/axiom/actions/runs/52064756006) 从创建到完成共 36 分 10 秒。三套原生构建依次 276、246、251 秒，各生成 7 个 PCH，Clang CAS 不可用，三套均冷编译。Headless 168 秒，目标步骤 574 秒，适配器 117 秒，其中构建边界 103.67 秒。同期 Web 在 macOS 结束后约 40 秒完成。
- 以 #265 和 #268 正式运行的双亲与树回放，均保留 20 类和 6 组。#265 从 30 项到 43 项，#268 从 31 项到 43 项。新增 10 个分套证明及两个托管 Web 证明，执行器变动还要分别验证 WebGL 和 ink-work。31 个历史样本保留旧下限。当前改动涉及执行策略，受信主线要求的 Headless 21 项都保留。用本地 6 组 43 项的计划模拟回执，逐项删除或逐组替换运行、尝试、合并、树或加一个未选项，73 个反例均须拒绝。上述单改回放只说明合入后选择的范围。
- 本地 arm64 Mac，10 逻辑核、16 GiB、Xcode 26.3、CMake 3.30.5、Node 22。固定一份安装的 macOS SDK、同一版本锁和 21 项原生测试，每次重建一张 259 动作的 iOS 图。下表只比较这两段的墙钟时间。RSS 是约每 0.4 秒采样并按两个进程组求和的峰值，可能重复计入共享页，不能当作整机峰值。

| iOS 工作及编译 / Node 上限 | 串行秒 | 并行秒 | 串行 / 并行峰值 MiB |
| --- | ---: | ---: | ---: |
| 设备 6 / 3 | 131.66 | 95.36 | 3994.7 / 3533.1 |
| 设备 4 / 2 | 154.43 | 102.48 | 3047.3 / 3274.7 |
| 模拟器 2 / 2 | 200.45 | 168.17 | 3373.6 / 2910.4 |

- 用 #268 正式制品 `17958373186` 在本地复算外层 ZIP 和内层 Web SDK 的 SHA-256，并校验清单修订 `b93faf52`。在同一修订的干净检出构建 macOS，然后载入本分支的验证代码，在本地运行身份下重放同机路径。设备用时 95.87 秒，接着并行的模拟器和 21 项 Headless 各用 150.84、117.19 秒，汇合后 Chrome 9.13 秒。模拟器 Ninja 编译池上限 6，Node 并发 3。这次没有同负载的串行对照，不能用两段之和推算节省量。此项只复现安装件与调度，后续正式 PR 必须使用自己的同轮制品和回执。
- 独立的本地组合复现使用 #268 早期的真实 Web 包和受测合并 `ec93e635` 的干净 macOS 构建，运行身份由本地夹具提供。先构建设备 96.51 秒，再并行模拟器 113.18 秒与 Headless 92.40 秒，汇合后 Chrome 6.91 秒。21 项、23 项 CLI、工程 CLI 4 项、工程 Node 6 项、浏览器导入 1 项、托管 Web 3 项、Demo 1 项均通过。另测无 Web 安装且无 MCP node_modules 的 CLI 23 项，选中原生 15、4、3 项与各自 Chrome 交接，托管会话无 CLI 路径 3 项。把本地有修改的框架配给干净 Web 时，真实管理页面报 `SDK_INCOMPATIBLE`，W5 浏览器也在原生 dirty 断言处拒绝。
- 同机单独 CTest 开启原生 CAS 两次为 12.06、12.55 秒，关闭为 20.04 秒。每次首图 71 次未命中，次图 71 次命中。小图改头文件和编译定义后仅 1 个不变单元命中，2 个重编。在另一段有后台负载的试验中模拟原生探针不可用，实际 Apple Clang 备用路径两次为 25.50、23.34 秒，冷构建 29.79 秒。另测源码、头文件、选项变化、未知参数、缺失及损坏均重新编译。
- 在含 #268 的主线重新验证两张图，关闭复用总计 20.63 秒，原生 CAS 用时 13.66 秒（首图 71 次未命中，次图 71 次命中）。模拟原生探针不可用，备用路径实编首图并在第二张图重用 71 个单元，两次总计 15.44、15.73 秒。另从实际 Apple CTest 入口复核双图计时与命中日志。以上均为本机测量。
- 每个组合各测一次，均通过，另有本地回归任务共享机器。这些对照没有模拟托管机的实际 CPU 或磁盘带宽。并行会拉长单个子任务，CLI 和浏览器也可能决定关键路径。会话场景新增了真实的托管交还验证，不能假定每条路径都更快。频次、资源、Web 到达时间、排队和其他平台均影响总时长，不能相加估算整轮收益。托管机并发、备用编译器的实际命中率和真实 GitHub 取消仍需正式运行观测。

### 维护和回退

- 运行 `python3 -m unittest tools.ci.test_mac_schedule tools.ci.test_mac_consumers tools.ci.test_build_boundary tools.ci.test_web_handoff tools.ci.test_pr_gate`。进程测试用真实子进程覆盖串行、失败、超时、信号和后代回收。回执测试覆盖未选、重复、缺文件、文件被替换、错轮和错树。同步维护 `mac_consumers.py` 的入口和最小数量、历史下限、平台步骤与门禁证据。
- 单独把 `pr-mac.yml` 的 `MAC_EXECUTION` 设为 `serial` 即可串行。删除适配器的 `AXIOM_PR_BOUNDARY_CACHE` 或设为 0 可恢复双冷构建。`tools/ci/policy/mode` 切到 `compare` 保留旧范围与已知新增义务。仍按受信基线合并两套计划。任何选中项缺证明都应阻断。

## 复验与回退

- 运行 `python3 -m unittest tools.ci.test_render_routes tools.ci.test_windows_warm tools.ci.test_web_handoff tools.ci.test_targets tools.ci.test_pr_gate`，并按[回放入口](pr-checks.md)验证冻结样本。检查 `pr-plan-1`、编译日志、按组通过的目标、同轮回执和 `Validate selected jobs`。本地 Mac 及 Linux 的 PCH 小图只能证明复用与失效机制，不能替代 MSVC、真实 RNW 链接或托管制品交接。
- 分流误判时将 `targets.json` 的 render、gestures 或 transforms 设为 legacy，保留新增义务。全局回退仍使用 `tools/ci/policy/mode`。工具链异常时成组回退两个 Windows 工作流、warm 脚本与其契约，保留完整 RNW。并行交接异常时同时恢复 SDK 输出、原先的 Web 前置、下载和门禁校验。经普通 PR 审核和受信下限验证，禁止接受空回执或手动改写状态。
