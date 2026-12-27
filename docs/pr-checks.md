# PR 检查范围与耗时口径

每次 PR 更新运行 classify 和固定的 pr-gate。分类器按合并基点至 PR head 的文件路径取并集，重命名检查新旧路径，删除按原路径。新入口拒绝差异失败、两次路径集合不一致、数量与事件不符或空差异。未知顶层路径保留全量。分类任务本身失败也不能放行。汇总要求每个选中任务成功，缺失、取消、失败和跳过都会阻断。

## P0 对照与 P1 轻量试点

正式 verify 的 Linux classify 复用现有差异与版本重建，在合并提交上核对 base、head 双亲。普通运行从 base 提取分类代码，首次安装或改策略时保留 base 的选择下限及模拟器要求。PR 修改工作流本身仍须独立审查，仓内脚本无法替代外部规则。草稿和已验证的等价运行沿用原分支。没有第二个门禁或第二套平台作业。

每次正式分类保留一天的 pr-plan 制品，含 plan.json。摘要列出前 200 条原因。baseline 为受信分类器对同一差异的结果，candidate 是试点计划，selected 才派发。策略变更时 trusted 包括主线要求追加的检查，floor_kept 列出候选没有选择、实际仍须运行的项。added 和 removed 只比较候选与基线。status 是 NUL 分隔的 Git name-status 字段序列转成的数组。逐个文件看 reasons 的 rule、lanes 及候选的 explanation、candidate，未知路径见 unknown。检查执行与组合回执仍以 pr_gate.py 为准。

```sh
python3 tools/ci/impact.py BASE HEAD MERGE CHANGED_FILE_COUNT
python3 tools/ci/impact.py --mode compare BASE HEAD MERGE
python3 tools/ci/impact.py --replay > /tmp/axiom-replay.jsonl
python3 -m unittest tools.ci.test_impact tools.ci.test_targets tools.ci.test_scope tools.ci.test_pr_gate
```

本地使用完整历史和实际两亲合并提交。不要检出或执行历史代码。tools/ci/policy/mode 通过独立评审变更，enabled 启用已审核缩减，compare 保留候选差异并派发现行选择与新增必要项，legacy 取消缩减并保留新增必要项。任何漏选、发布方无法识别门禁或证据不完整时回退 legacy。当前 PR 的模式编辑不能给自己减测。重放始终检查 enabled 的冻结预期。

### 修改分类规则时如何派发

classify.py 的 PR_PLAN_INPUTS 只登记 Linux 直接消费的路径。修改任一登记文件都在 classify 读取完整 Git 历史并重放，文件增删和改名两端都参与判断。ci 作业运行工作流语法、分类与门禁负例、路由及发布边界、ABI、FC08 和文档检查。若另选 docs，文档检查由该作业运行一次。删除必要的脚本、测试或数据使对应步骤失败。独立的 pr-gate 仍要求 ci 成功。

| 路径 | 直接消费者 | 更新后的受信基线单改 |
| --- | --- | --- |
| tools/ci/impact.py、tools/ci/test_impact.py | Linux 选择、对照及其契约测试 | ci |
| tools/ci/policy/history.tsv | 双亲差异重放与冻结预期 | ci |
| tools/ci/policy/mode、tools/ci/policy/notices.txt | 试点模式与通知两态证明 | ci |
| 同时改以上五个输入及 docs/pr-checks.md | 以上检查及文档校验 | ci、docs |
| 五个输入加 sdk/react-native/windows/AxiomModule.h | RNW 宿主、Windows SDK 和适配器 | ci、rn、rnw、windows |
| 五个输入加 sdk/native/src/metal_surface.mm | 共享原生消费者 | ci、rn、rnw、windows、apple、macos、android |

P0/P1 首次安装沿用 772a44ec 的分类规则，#261 清理后的基线为 db121ecb。旧规则把这五个路径各自视为 17 项共享输入，加文档共 18 项。候选为 ci、docs，但实际派发保留 18 项。表中更新后的选择来自本地模拟，只有主线接受新分类器后才适用。不得直接用工作区运行 impact.py 的输出代替带下限的派发。

策略改动从 base 提取受信分类器，先生成同一差异的下限。再用候选的 `--floor` 取并集，核对下限文件摘要、合并身份、模拟器和 Mac 模式。主线已有历史表时，重放用 `--trusted-history` 保护已登记样本、原有证据及检查下限。仅当主线尚未安装该规划器时，使用旧 classify.py 并强制重放。replay_inputs 可核对触发重放的路径。其他 tools/ci 文件沿用各自消费者，未登记的工具仍选共享构建与基础设施。可执行位、异常文件类型和 PR 门禁写权限变更触发保守检查。

### 低风险边界

- 普通 Markdown 保留 docs。docs 下的非 Markdown 输入追加 ci，已知可执行源码和头另加共享检查。ci 真实运行 ABI 清单检查和 FC08 当前输入哈希检查。历史物化来源保持原覆盖，不能由哈希验证推断已运行产品测试。
- version_scope.py 从旧字节生成补丁版本、声明、包及锁，合并树对 base 再核一次。任一受管文件不符时保留消费检查。无关文件独立取并集。正式通知与共享发布流程保留 ci、release。未证明独立的新发布工具继续旧路线。
- notices.txt 每行是缺席和存在两态的 SHA-256 指纹，算法见 impact.fingerprint。绑定普通文件模式、路径、完整工作流、脚本、成对测试的前后字节、正式发布入口、发送器、注册表回执及导入的恢复脚本。准入需共同祖先与 head、base 与合并树两组证明一致，并双向搜索调用点。任一字节变化、额外调用者、非成对删除、策略同改或未登记的发送逻辑不能沿用证明。仅匹配名称或消息版本没有效力。
- 首条记录审核的是手工确认、主线与操作者限制、只读权限、固定 checkout、一次运行及一次尝试、准备和发送分离、发送前消费票据、模板摘要与唯一发送目标。正式模板、网络失败和模拟 POST 由 tools/release/tests/test_wecom_release.py 验证，临时入口存在时同套件验证超时、重复和原始资产。删除后要求旧入口引用消失且恢复完整旧测试。新通知需另行评审实际调用、权限、依赖、模板及模拟发送，先在独立策略变更登记两态，不自动学习新脚本。
- Web 服务实现或服务回归测试改动保留 headless，以复用 pr-mac 的已安装服务器步骤与 Web 收据。这里保守地连带运行现有组合任务，不拆平台。

## P2 按目标派发与 P3 消费者传播

Linux 的 classify 检查差异完整性、合并双亲、格式、规则版本和任务引用。普通 PR 使用 base 的 `tools/ci/impact.py` 和 `targets.py`。变更策略或登记的执行工作流时，先用 base 的 legacy 模式算强制下限。独立检查还要求受信的任务、执行作业、前置条件和模拟器选择完整保留。首次引入时旧主线没有目标清单，原有任务全部保留。只改选择器或回放表仍走 Linux 契约和真实历史重放。改 `tools/ci/target_checks.py` 会实际调用跨平台执行器，并验证 CLI、Apple 编译、原生 ABI、材质、工程文件、JNI、协议、WebGL、RNW、渲染、资源、原生链接和五组运行时检查。

渲染和交互的分流、Web 制品交接、Windows 链接范围、样本逐路径回放与回退步骤见[提速验证记录](pr-speed.md)。

### 如何读计划与回执

- `apple_targets` 是分类和门禁共用的精确名单，取值为 `macos-arm64`、`ios-arm64`、`ios-simulator-arm64`、`adapter`。其中 `apple` 大类只表示有 iOS 构建或适配器验证。看每条原因的 `apple_targets`，再看汇总及 `trusted_apple_targets`。旧主线未提供细分时，`apple` 至少要求设备、适配器，按原 `simulator` 开关追加模拟器。合入新规则的 PR 仍须满足旧下限。

- `selected` 保留原作业分类。`targets` 是必须实际执行的附加任务。`execution` 列出每项的执行组及所需作业，`groups` 只控制固定的执行入口。最终作业取决于两层选择。普通网页不申请 Mac，RNW 不带图形时不申请独立的 Windows SDK 和 WARP。Linux 目标作业只在有对应任务时启动。
- `reasons[].target_rule` 的 owner、edges、evidence 和 decision 记录来源、提供者到消费者的路径、构建或导入声明和回退原因。代码中的 CONSUMERS 沿接口传播，按节点去重，循环到已访问节点即停止。PREREQUISITES 只排序必需的构建或验证前置，出现环或未知任务直接失败。Web ZIP、原生安装包等构建前置不会自动触发其全部消费者。
- 门禁按运行、合并提交、树、策略摘要、分类轮次、精确任务集合核验。每个执行组只能回报自己的已通过项。相同运行内的上游成功项仅允许从分类轮次到当前轮次间复用。缺项、错误的合并树、未来轮次、分类后任务被改写、未运行的选中作业、上传失败都会阻断。原来的 Windows 组合标记、Apple 分项及上传 ID、Web ZIP 摘要和已安装服务证明仍是必要条件。
- `pr-gate` 的 `Validate selected jobs` 仍为唯一正式门禁。等价说明更新、草稿、容量恢复、受审机器的准入和正式发布来源规则不变。执行器只有固定的作业和命令，PR 路径不成为命令。不授予签名、部署或发布资格。发布者、主线全量回归与专用真机验证独立。

### 允许缩减的精确路径

下表是单独修改实现时的预期派发，列举的是验证入口，不代表这些平台均已实跑。只考虑普通文件的原地编辑。共同祖先、head、base、受测合并四份文件模式必须匹配，构建或导入声明必须与受信摘要吻合。跨文件移动、增删、改权限、改宏或平台条件、改接口、声明漂移、策略同改和未知输入都保留原覆盖及新增必测项。

| 实现 | 关键依据 | 作业与验证 |
| --- | --- | --- |
| runtime/render/src/webgl_surface_backend.cpp | runtime/render/CMakeLists.txt 的 Emscripten 条件与私有源 | Linux Web 构建检查 Emscripten、Skia、Ninja 对象，Chrome 必须观察到 WebGL 上下文丢失及恢复。该记录不证明硬件 GPU |
| sdk/react-native/windows/AxiomModule.h | AxiomPackageProvider.h 引用及 AxiomReactNative.vcxproj | rn 合同和托管 rnw。安装同版本 DLL，检查依赖、自动链接、规范和弹窗生成头、MostormAxiom.dll 与宿主 EXE。涉及表面、窗口、D3D 或其他图形信号时追加 windows，保留 G0 WARP 和独立 SDK 用例 |
| sdk/native/src/metal_surface.mm | sdk/native/CMakeLists.txt 的 APPLE 分支 | 一台托管 Mac 编译 macOS、iOS 设备和模拟器，核对三个对象和适配器。Metal 变更还必须执行 SDKAppleHost 的挂接、卸载和重挂接，不能以编译成功替代。一般执行器或 ABI 改动只要求此宿主编译 |
| sdk/native/src/android_surface.cpp | 同一目标的 ANDROID 分支，sdk/android/CMakeLists.txt 链接实际安装库 | rn、Android 两个 ABI。同一运行交接校验过的未发布安装件，构建产品 JNI，核对头文件、ELF 架构、16 KB 对齐、导出，在 G0 的 x86_64 模拟器内另行加载产品库并调用 initializeRuntime。G0 应用自身的 instrumentation 继续执行 |
| runtime/interaction/src/selection_session.cpp | runtime/interaction/CMakeLists.txt | Linux G4SelectionSession、G4EditorHistory 与 Web |
| runtime/input/src/input_router.cpp | runtime/input/CMakeLists.txt | Linux G4InputRouter 与 Web |
| runtime/control/src/canvas_control_service.cpp | runtime/control/CMakeLists.txt | Linux DUIM1Control 与 Web |
| sdk/native/node/project-bundle.mjs | MCP headless/owner.mjs、tools/axiom-cli/project.mjs、tools/release/demo_package.py | Linux 两组 w6-project 读写、Web 与 MCP，Mac 安装后验证 owner、Native、Chrome、Demo、CLI 和受管项目往返。格式或版本变化再保留原生范围及两端 CLI |

### 接口、生成物和混改

- 已登记的受管 Web 适配器或页面局部修改走 `managed-web` 和 `project-cli`。共用格式、公开接口和未确认的变更保留 `project-roundtrip`。Mac 在同轮安装的 Web SDK 上验证浏览器交接、断连保存和只读恢复。安装包的 `axiom.wasm` 与入口同级，加载器为 `internal/axiom.mjs`。恢复测试通过独立 Native 读取器的 `readBuildInfo()` 取得构建身份，有开发清单时还会核对清单。PR 安装包保持未发布状态。Node 失败时日志只摘录测试序号、文件行号、错误码和有限的断言字段，失败会阻止该组回执。
- 普通 Web 与页面沿用 Linux SDK 及其已知使用方。#252 类服务启动保留已安装 Web 的 Darwin 检查。与 headless 同选时只由该组合跑启动回归。Web、MCP 和 Mac 共用同轮 Web 产物。RNW 与 Metal 一起修改只合并对应义务，不会单独触发 Android 或 Web。
- RN 中央 `src/specs`、平台配置和暂存工具按 `tools/release/native_package.py` 的实际复制关系追加 Windows、Android、iOS、macOS。Windows 的 Demo 弹窗另由 AxiomDemo.targets 生成。Android 编译 Kotlin 和生成的 NativeAxiomSpec，Apple 分别构建两个未签名的 Demo 目标。只改平台桥接保留对应宿主。JNI、模拟器和 G0 适配器不证明真机交互。
- `native.h` 与导出表追加 Mac 符号比对、C 消费及无窗口测试、JNI、RN 三组宿主、Windows、CLI 和原生 Headless。Windows DLL 头保留其 SDK、ABI 和 RNW 验证。CLI 独立修改也将 macOS 编译和测试放入同一台托管 Mac，矩阵保留 Windows。只需项目 CLI 使用方时，复用 Mac 已安装副本。
- 协议输入传播到私有 Session 和下游使用方。协议包由现有打包入口重建并比对生成物，运行原生与 Node 双向用例，再在 Chrome 中加载安装后的包，验证 20 种操作、64 位整数和未知字段保留。命令合同另跑 generate.py --check 和 TypeScript 类型用例，CLI CTest 保留 C++ 与协议向量验证。SkSL 变化保留 Web、Android、Windows 和 Apple，核对实际 Ninja 生成命令，再运行 Skia 材质与视网膜预览测试。新建但没登记的着色器会失败。
- 未逐一证明的共享实现、公共接口、构建入口和动态关系继续使用旧范围并追加已知消费者。当前图是审核过的增量边界，不能推导全仓任意新符号的依赖。删除已登记测试仍会调用相应用例，缺失或空结果阻断。测试内部断言的充分性仍需审查。

### 单台托管 Mac

`tools/ci/mac_consumers.py` 分别记录 W5 控制器、所有者、网关、多板权限、服务和浏览器交接，以及 W6 原生工程、服务导入、写入和恢复。选中 Headless 就要用已安装的 Mac 和 Web SDK 跑实际 Chrome 交接，逐文件验证无跳过，原生与浏览器都要给出回执。MCP 代理和网关还覆盖托管页面交还后的会话，普通 CLI 主程序只需原生 CLI 与 Windows。公共接口走完整工程消费链。混改取并集，早于分套的受信基线按原来全部 Headless 测试处理。

设备、模拟器和桌面各有自己的图。两张 iOS 图都需要时先做设备，再把模拟器与完成安装的原生消费者并行。没有已选原生消费者时按顺序构建。工具链、并发上限、串行开关、测试对应关系与本地复验见[单机 Mac 的执行顺序和消费者选择](pr-speed.md#单机-mac-的执行顺序和消费者选择)。

### 维护和回退

1. 对照真实 CMake、包导出、宿主暂存、源码导入和反向调用。只在 `tools/ci/policy/targets.json` 登记已复核的模块。构建声明漂移时先保留宽范围，复核后再提交新的 SHA-256 摘要。不得根据单条历史路径自动更新。
2. 每个模块有 enabled、compare、legacy 三态。compare 保留候选差异，实际取旧范围和新义务并集。legacy 撤销该模块的缩减，已知新增检查仍执行。首次确认漏选、无效证明或发布方无法识别时，单独把受影响模块改回 legacy。全局回退使用 `tools/ci/policy/mode`。若执行器自身故障，应修复或回退对应实现，不将缺少的证明写成成功。
3. 先用历史下限和对应的单改、混改、跨目录移动、未知输入、禁用构建、缺回执及旧树反例验证。修改分类文件不能给当前 PR 减项。恢复 enabled 前检查正式 PR 的实际作业、条件跳过、产物和门禁日志，另行核对受测合并树。

### 冻结回放

history.tsv 保存 31 个合并提交及期望选择，含 #208 的真实改名。#250–258 的 observed、run、conclusion 来自已有运行记录，核对 GitHub Git commit API 的受测树与最终合并树一致。其余 22 个仅由最终双亲恢复差异，缺当时选择和临时合并记录，以短横标出。回放使用当前规则，不能当作实跑。缺 Git 对象或期望不匹配会中止。

- #257、#258 各从 18 项减到 ci、release，去掉通用 15 项与 infrastructure。三条路径由已审核通知证明接管。未测实际节时。
- #252 的历史选择 17 项，现行基线 6 项，版本重建及服务规则已演进。试点补 headless 到 7 项。#250 的历史失败保留，现行重放较日志多 identity、rnw、web_server，试点不再缩减。
- 按作业分类，#222 变更 native.h，追加 CLI，其余 27 项不变。另有 8 个样本含目标任务，最低要求见 minimum_targets。旧日志未采集这些新任务。#254、#255 保留四项，release-mac.test.cjs 有浅检出反例。#256 保留 18 项，test_recover_241.py 覆盖 schema、本地安装、原件和重复写入。#251 只比较 verify 记录，不将 metadata 视为第二次实跑。


| 改动示例 | 额外检查 |
| --- | --- |
| docs、技能、Orca 插件 | 各自的空白检查、场景与元数据、固定哈希的 Orca 宿主测试 |
| MCP | Web SDK 一次，复用同次构建的包验证 MCP |
| Live 或 Live 协议 | Live、MCP、Web、RN |
| SDK 独立协议包 | 协议生成、打包及消费者 |
| SDK 公共 JS API | Web、Orca、MCP、场景技能、RN |
| Web SDK 或平台实现 | Web、Orca、MCP |
| Web Demo | Web、Live |
| RN 公共 TS、Demo 共享源码 | RN 包和宿主合同、工程文件 JS 测试 |
| RN 平台包、宿主或桥接 | RN 加对应平台，Apple 共享桥接含 iOS 与 macOS |
| Windows Demo、Windows 专用验证 | Windows SDK 与适配器 |
| macOS 实现 | macOS ARM64 编译与 RN 合同 |
| 共享运行时、底层协议、根构建 | G0、G1、协议、Web、Windows、iOS、macOS、Android、适配器、RN、Live、MCP、Orca、技能 |
| 工具链和工作流 | 共用覆盖加基础设施，涉及生产器时加对应合同。精确登记的路由、分类和门禁见下表 |

上表为旧作业范围，精确规则及额外任务见 tools/ci/classify.py 和 tools/ci/targets.py。Apple 按 [SDK 和适配器的消费关系](pr-speed.md#apple-组合验证) 选择。Android 保留两个 ABI。RN 合同测试不代表真实设备交互或发布资格。main、正式 SDK、专用真机与 soak 继续按原工作流执行。PR 不产生发布身份。

## 对照

[PR 205 的检查](https://github.com/Mostorm-Labs/axiom/actions/runs/51309210963) 实测最终成功 20 项，含第二次尝试总计 35 分 05 秒。第一次 Windows SDK 排队 12 秒，执行 22 分 14 秒。按相同文件清单离线重放，新规则预计 7 项，包括分类、RN、Live、Web SDK、Windows SDK、Windows 适配器和汇总。减少 13 个任务并不等于墙钟时间缩短 65%。Windows 编译仍可能超过 5–10 分钟目标，新规则在该历史提交上的实际排队和执行时间未知。

计时按单次 attempt 的 job started_at 减 created_at 和 completed_at 减 started_at 计算。总时长按 run 创建到完成计算，包含依赖等待和重试，不累加并行任务。首次安装的下限可能与后续路由改动不同，应分开统计。

## 主线脚本与平台检查

分类器先匹配下列精确路径，混合修改按并集处理。仅主线分配控制器
main-route.cjs 由 main-regression 调用。PR 的通用分配、发布编排、
主线总工作流、公共编译工具、锁文件和协议仍走原有保守规则。
新增未识别的 .github 脚本不继承相邻文件的精简规则。

| 变更 | 除 classify、pr-gate 外必需的检查 |
| --- | --- |
| main-local-mac.yml、mac-checkout.sh、mac-identity.sh、mac-tools.sh、main-mac-python.cjs 及其测试 | ci 和 mac_host。托管 macos-15 上使用系统 Bash 做语法检查，并在 Darwin 上模拟身份与准入。Ubuntu 检查主线工作流和汇总语法、分配行为、发布边界及队列合同 |
| main-route.cjs、main-route.test.cjs、分类器列出的独立 CI 合同测试 | ci，含父运行读取及队列测试 |
| main-local-win.yml | ci、Windows SDK、Windows 适配器与 RN 合同 |
| apple-adapter.sh | ci、iOS 设备及模拟器编译、Apple 适配器 |
| 路由 README 或 docs | docs |
| 分类器、版本范围、PR 汇总实现及对应测试、pr-gate.yml | ci 和真实历史重放。策略修改额外取受信基线与候选并集 |

mac_host 不接入自托管组，不运行真实发布操作。Mac 准备脚本也供发布使用，
因此保留发布边界测试。PR 的 SDK 打包作业不调用这些主线分配脚本，
无法验证双机身份或 Python 选择。此类路径移除无关构建，保留针对脚本的
直接验证。涉及 SDK 输入时继续做相应平台构建。主线和 PR 的源码树、
工具链、消费者及发布身份可能不同，不跨运行复用绿灯、缓存制品或收据。
普通合入不跑完整回归。只有正式 SDK 发布在来源核验后跑候选提交的完整回归。PR 结果不能替代发布证据。真机和 soak 不变。

### 近期文件清单离线回放

- [#218](https://github.com/Mostorm-Labs/axiom/actions/runs/51493746962)
  最终 44 项成功、13 项条件跳过，含补跑墙钟 43 分 43 秒。首轮 ci
  排队 3 秒执行 14 秒，Windows SDK 排队 16 秒执行 18 分 09 秒，
  Web SDK 排队 17 秒执行 12 分 49 秒。iOS ARM64 首轮取消，第二轮
  排队 4 秒执行 5 分 20 秒。按 7 个文件回放预计执行 5 项，减少 39 项。
- [#220](https://github.com/Mostorm-Labs/axiom/actions/runs/51503175693)
  读取时仍在运行，30 成功、8 执行中、1 排队、13 跳过。ci 排队 3 秒执行
  12 秒，Android x86_64 排队 2 秒执行 4 分 10 秒，macOS 原生构建排队
  5 分 10 秒。按 6 个文件回放预计同样执行 5 项。

两组预测均为 classify、docs、ci、mac_host 和 pr-gate。排队从作业创建
算到开始，执行从开始算到结束。并行时间不能累加。新规则下两组均未实跑，
托管 Mac 排队仍可能超过 5–10 分钟。修改分类器自身的 PR 依据受信基线保留必要验证。

## 托管 Apple、元数据编辑与容量恢复

适用基线为 43f152fe0（已含 #215）。三条路径彼此独立，回滚时先移除容量控制器，再移除元数据判定，最后还原单项 Apple 调用。

| 默认托管范围 | 之前 Mac 分配 → 现在 | 之前 → 现在实际执行 job 数（计划，不计条件跳过） |
| --- | --- | --- |
| 仅 mac_host 或单独桌面 SDK | 1 → 1 | 1 → 1 或 3 → 3 |
| 设备与适配器 | 2 → 1 | 6 → 3 |
| 设备、模拟器与适配器 | 3 → 1 | 9 → 4 |
| 上行再加桌面 SDK 和 mac_host | 5 → 3 | 13 → 8 |

只统计所列路径。全量中 Skia、Semantic 等独立供应链不计入上表且分配不变。
保持各角色 required 和 pr-gate 名称。Native 和 GT-G0-13 从 job 变为
同名步骤，日志和证据按目标独立。共享一次 checkout、Python、Node 22 和
CMake/Ninja 准备，适配器单独切到 Node 24.18。失败后继续采集其他角色结果，
门禁同时要求角色成功和整组上传成功。池开关开启时沿用原逐项路由，
不把可能接单的本地任务混进托管组。主线、签名、制品交付和发布不变。

[原生两项首轮](https://github.com/Mostorm-Labs/axiom/actions/runs/51504490970/attempts/1)
分别排队 751、352 秒，执行 270、340 秒。适配器首轮未接单，等 1146 秒取消，
[补跑](https://github.com/Mostorm-Labs/axiom/actions/runs/51504490970/job/159184853084)
排队 3 秒执行 129 秒。粗估串行执行 739 秒减去重复准备，加一次未知排队。
若三台同时空闲，原并行关键路径约 340 秒，串行可能更慢。单 runner 减少排队
机会和重复准备，不能据此承诺 5–10 分钟。这里混合两轮样本，未测 CPU 峰值。

[同提交 #209](https://github.com/Mostorm-Labs/axiom/pull/209) 的
[首个](https://github.com/Mostorm-Labs/axiom/actions/runs/51393164771)、
[第二个](https://github.com/Mostorm-Labs/axiom/actions/runs/51393301548)、
[第三个](https://github.com/Mostorm-Labs/axiom/actions/runs/51393302706)
均为相同 PR、head 和 base 的 pull_request，39 秒内创建，前两个取消。
时间线记录 17:22:12 UTC ready_for_review，API 未保留每次 action，
无法认定三次有效输入都相同。取消 ready_for_review 触发，保留打开、更新、
重开和改目标。相同输入串行，合法重跑按轮次隔开。仅同仓 main 纯编辑且隔离池关闭时，
用只读 API 比对工作流、PR、操作者、head、base、合并 SHA、文件数和原始
首轮成功汇总的真实校验步骤。不可链式继承。未命中正常全跑，API 故障阻断。
纯编辑命中时只跑分类和带原始运行链接的汇总。不同提交不互相取消，
快速连续推送可能保留更多旧任务。

容量控制器须进入默认分支后才能收到 completed 事件。只接受同仓 luckievan
提交及触发、当前 main 基线和合并 SHA 一致的首轮失败，限已知托管 Mac job。
必须同时出现未接单 failure 与 ARM64 容量 notice，零 runner、零步骤，
仅允许对应下游汇总失败。单项调用 job rerun，多项在核对完整集合后仅一次
rerun-failed-jobs。检查不完整、人工取消、真实失败、新运行、非首轮均不写。
写权限 job 不检出代码或加载 PR 产物。最后一次 GET 和 POST 之间没有原子锁，
手工操作仍存在极短竞态，失败不重发。历史 #209 第二轮及 #215 整轮取消
均不符合资格，#221 注解作为模拟样本，旧运行缺新标题，不能据此触发。

后续先量 Windows 工具准备及编译分段，再按工具链、目标和锁摘要隔离 C++ 缓存。
其次核对 Semantic 辅助任务的目标和失败粒度，再研究同一信任域同一构建的
Web 产物复用。最后才评估 PR 与主线分层，要求有跨平台等价证据及回滚门禁。

### Build reuse in hosted PRs

* The Windows SDK lane probes registered 14.51 installations and rechecks the
  activated x64 compiler and linker. On a miss, VS Installer runs alongside
  pinned Python tools and locked Skia preparation. No VS tree is transferred.
* Public same-repository PRs can restore up to a nominal 400 MB of ccache
  data per Linux Debug lane (G1 and native Semantic consumer). Separate PR,
  compiler, configuration, lock and lane prefixes allow reuse after an edit.
  Preprocessed sources include generated headers. Every build still links
  and runs its tests. Only successful builds save objects. Main and release
  never consume these entries. Tool and cache setup are optional.
  Run `python3 tools/ci/check_compiler_cache.py /path/to/ccache` with 4.14.4
  for cold, incremental, invalidation and corruption probes.
* Semantic consumer preflight and result own lock detection and matrix
  enforcement. Native and cross targets still run in parallel.
* Web and MCP select one Web producer. MCP verifies a run, revision, attempt
  and archive digest receipt before package validation. A downstream retry
  can use an earlier successful producer in the same run. The cross-target
  Semantic probe has different inputs and remains independent.

[Reference attempt](https://github.com/Mostorm-Labs/axiom/actions/runs/51515120210/attempts/1)
had 83 jobs including 27 skips. Replaying that selection removes two jobs
(81 total). Outer detection and result queued for 799 and 2 seconds and ran
for 8 and 3 seconds. Queue savings depend on capacity. Windows installation
took 265 seconds with up to 15 seconds of independent work to overlap.
Linux consumer build and test took 855 seconds and Web verification took
724 seconds. Neither duration is an estimate of savings. Compare restore,
tool setup, build, cache save and end-to-end gate times on matching changes.
