# PR 渲染分流、Windows 编译复用和 Mac 并行验证

适用范围是 [PR 检查](pr-checks.md)。保留分类、每项执行证明和唯一的 `pr-gate`。正式发布、签名、主线全量回归和容量恢复控制器不变。本文的「类」指计划中的 `selected`，不是机器数。目标指需要在执行组内产生通过回执的 `targets`。

## 如何选择

- `tools/ci/render_routes.py` 按已核实源文件、私有头的直接引用、`canvas_runtime_render` 的库声明和实际 CTest 驱动分组。共同祖先、base、head、合并提交中的常规文件、构建声明和两份差异必须符合规则。新增、移除、移动、类型、构建图、平台宏、导出或未知包含关系变化均保留原范围。无法完整取差异时拒绝分类。混改按并集合并，策略修改仍受主线下限约束。
- 普通私有渲染实现保留 android、apple、headless、macos、rnw、web、windows。Web 在 Chrome 中验证 WebGL 丢失与恢复，Windows 有独立 WARP 回归与真实链接，Apple 保留设备、模拟器和桌面构建，Android 两种 ABI 的 JNI 和模拟器加载均保留，安装后的 Headless 仍消费同一次 Web 构建。独立 WebGL、Metal 和 Android 表面继续按平台构建条件处理。公共头、ABI 和未知来源不能获得私有实现的缩减。
- 纯测试只要能确认是已注册的原地修改，就由一台托管 Mac 使用同一已安装 SDK 对应的本机构建目录编译驱动并执行 CTest。独立审查机分派不能替代 Mac 的目标回执。仅测试驱动追加 `-UNDEBUG`，生产库仍用 Release。按任务合并构建目标，校验 JUnit 精确集合，禁用、缺失、未执行或失败均不出具回执。
- CPU 精确核与协议、几何与擦除、帧与可见性、缓存、文字、Headless、GPU 恢复和画笔共八组 18 项。额外四项从真实树中读取 CTest 名称和驱动配对。缓存、几何、文字、画笔和 Headless 的相关改动追加已登记的合批、边界与对象连续段用例。删除旧登记仍要求执行，防止静默缺测。SkSL 另核对实际生成命令及材质。资源脚本还被 `verification/runtime_qualification/CMakeLists.txt` 调用，Linux 用全字节范围样本生成头并编译执行，验证字体原有接口。
- `runtime/interaction` 的 gesture_arbiter、multi_contact_coordinator、viewport_constraints 选 `gestures`，transform_session、transform_handle_drag、eraser_session 选 `transforms`。六个已登记驱动单改仅需 Linux，六个实现另加 Web。前两组共七项，与选区、历史、控制、路由的四项复用同一 Debug 图。未登记的普通 C++ 保留原消费者。

## 历史回放和边界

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

Linux 分类后 Web SDK 与已有独立原生工作的托管 Mac 并行。Mac 依次完成原生安装、选中的设备和模拟器验证、原生消费者，在首次安装 Web 前汇合。纯 Web 不申请 Mac。纯安装启动验证和单独 MCP 等待 Web 成功后按输出 ID 下载。组合路径只执行一次安装启动回归。受信图同时要求 SDK、托管 Mac 及全部选择项成功。

`web_handoff.py` 只在下载步骤使用只读令牌，重定向不转发令牌。每 15 秒核对一次，最长 900 秒，步骤另有限时。要求同一正式工作流、运行、PR head、生产轮次、受测合并和树、唯一成功生产作业、唯一未过期制品、ID、大小、外层 SHA-256 和唯一内层 SDK ZIP 摘要。下载后再次核对运行状态。上游失败、超时、截断、歧义、旧树、包损坏或已有目的目录均阻断。门禁独立比对两端制品身份、分类树及已有安装回执。

保持原容量控制器的作业名与两次恢复预算。正常只接受当前轮次。定向恢复会将成功的 Web 作业复制到新尝试，分配新 ID 和创建时间。只在原 Mac 未分配、零步且容量取消形态匹配，复制条目完成早于创建、执行器、起止及步骤完全相同，且没有新生产者时，才沿同一运行追溯原生产尝试。真实重新构建后必须用新件。是否允许发起恢复仍由既有控制器核对基线、注解和失败集合。

- [#263 正式运行](https://github.com/Mostorm-Labs/axiom/actions/runs/52036602491) 总耗时 1773 秒。Web 排队 2 秒、执行 421 秒，Mac 排队 3 秒、执行 1226 秒。Windows 比 Mac 晚 40 秒结束，之后门禁排队 4 秒、执行 9 秒。原生三段共 643 秒，理论最多重叠约 421 秒，仅提前 Mac 不会缩短当时的 Windows 关键路径。
- [#264 首轮](https://github.com/Mostorm-Labs/axiom/actions/runs/52044300427/attempts/1) Web 排队 3 秒、执行 468 秒。Mac 零步未接单，902 秒后取消。Android 模拟器作业持续 1167 秒，决定首轮门禁启动时间。[第二轮 Mac](https://github.com/Mostorm-Labs/axiom/actions/runs/52044300427/job/160929531950) 排队 605 秒、执行 897 秒，原生三段共 653 秒。只在有容量且耗时可比时，原生与 Web 才可能重叠约 468 秒。恢复轮复用首轮 Web，无第二次构建。
- 以上是旧运行和重叠上限。新增加的真实渲染测试、资源探针、排队和机器差异均会改变最终耗时，须以新正式运行的门禁完成时间复核。

## 复验与回退

- 运行 `python3 -m unittest tools.ci.test_render_routes tools.ci.test_windows_warm tools.ci.test_web_handoff tools.ci.test_targets tools.ci.test_pr_gate`，并按[回放入口](pr-checks.md)验证冻结样本。检查 `pr-plan-1`、编译日志、按组通过的目标、同轮回执和 `Validate selected jobs`。本地 Mac 及 Linux 的 PCH 小图只能证明复用与失效机制，不能替代 MSVC、真实 RNW 链接或托管制品交接。
- 分流误判时将 `targets.json` 的 render、gestures 或 transforms 设为 legacy，保留新增义务。全局回退仍使用 `tools/ci/policy/mode`。工具链异常时成组回退两个 Windows 工作流、warm 脚本与其契约，保留完整 RNW。并行交接异常时同时恢复 SDK 输出、原先的 Web 前置、下载和门禁校验。经普通 PR 审核和受信下限验证，禁止接受空回执或手动改写状态。
