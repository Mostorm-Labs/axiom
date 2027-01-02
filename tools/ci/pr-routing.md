# PR 验证分工与交接

自动 PR 仅在 Linux 和 Windows 上运行，Apple 逻辑契约由 Linux 验证。原生 Apple 验证保留在手动验证和正式发布回归中。旧 PR Mac 调度和容量重试已退役。当前策略见 [CI 验证说明](../../docs/ci-release-verification.md)。

## G5 渲染回归

`impact.pr_dispatch` 在移除历史 Mac 任务时保留 G5 义务。core、Runtime、已识别的 render 驱动、G5 样本与相关构建和执行器改动同时选择下列两个任务。两个 job 独立构建，`pr-gate` 核对同一合并树的两份 target_proof。版本专用、草稿及等价元数据事件沿用原规则。

| 任务与执行器 | 测试范围 |
| --- | --- |
| g5-linux → target_linux | 原生 Debug，无 Skia。锁中没有 Linux 原生 Skia。13 项覆盖模拟完成服务的 GPU 资源回收、瓦片预算、损伤、布局、共享场景、局擦与原子恢复。 |
| g5-windows → g5_windows | MSVC x64，锁定的 Windows Skia Release。独立测试目录启用 CPU pending、mask sharing 与 Runtime qualification，不安装产物。原 111 项包括上述 13 项，以及 Raster 高密度笔迹、精确局擦、长查询路径、历史缓存、重放复用、资源租约等。 |
| 受信 Mac → rn-execute / native | 在原有自托管 Apple 作业的完整第二份 checkout 中复用已核验的 macOS 依赖，G1 成功后运行原 65 项，包括 SDKAppleHost、NearHubAppleQualification、Metal 像素与提交完成、临时资源回收、8 个 postworker 模式和两项 Runtime 回放。正式回归核对步骤结果。没有新增调度或 PR Mac 路径。 |

[g5.py](g5.py) 独立列出各平台驱动，[g5_modes.py](g5_modes.py) 按平台逐项约定完整参数和顺序。构建时核对两份清单，CTest 发现时核对可执行文件、参数和反转或跳过属性，执行后核对整套 JUnit 回执。例如 UR2B 的 Parity、Locality、Invalidation、Pressure 使用 CPU，BodySharing 先在 Metal 上绘制。Postworker 的 preview-gles 依旧使用真实 Metal 上下文。DPR4 的 G5HighDensityInsertedInk 使用超过软件 8 Ki 像素上限的宽笔迹，在 Metal 保留原断言。独立的 G5HighDensityInsertedInkRaster 在软件预算内验证相同的保留比例。混合驱动在 Mac 加测 GPU 断言。计时专用的 `AXIOM_ENABLE_FRAME_TIMING` 不在这组配置中。

在 `3b2b3df45` 上，#472 的 PR 投影只剩 jni、selection、webgl、windows-link。[Linux 日志](https://github.com/Mostorm-Labs/axiom/actions/runs/53276716745/job/164989889932)的目标测试仅有 G4SelectionSession 和 G4EditorHistory，[Windows 日志](https://github.com/Mostorm-Labs/axiom/actions/runs/53276716745/job/164989890105)的 34 个 SDK 用例没有 G5。正式标签的 `main-regression` 使用公共回归路径，实际的[原生 Apple 作业](https://github.com/Mostorm-Labs/axiom/actions/runs/53156706835)在 `rn-execute.yml` 运行 Mac G1 和 Apple 适配器。非 Apple Headless 的 render 目录原有 111 个 G5 注册名，含 21 个仅在 Metal 上有效的模式。独立 Windows 测试配置保留其余 90 个，增加 16 个，再加上 scene 的 5 个。原先非 Apple 直接返回成功的导航遮罩模式已分出真正的 Raster 和租约检查。

Windows 在原 111 项上增加 `G5CpuContourReuse` 和三个独立的 Raster 入口，共 115 项。受信 Mac 保留全部 66 项。`G5NavigationMaskReuse_filled-raster` 验证 4 种填充，`G5NavigationMaskRepair_repair-interleaved-raster` 验证 8 组交错、逐出与裁剪组合及拒绝恢复，`G5TemporaryRetirementSafetyRaster` 使用真实预算、回收队列和模拟完成服务。原 Metal 组合继续执行两种后端和真实 GPU 压力场景。

两边都运行 `G5CpuContourReuse`，覆盖多起点的圆笔、记号笔交错和不同 seed、真实同槽但后续节点不同的几何、逐出重建及冷绘像素。原 `G5CpuLocalExactIdentity` 的输入、执行顺序和断言不变。原 `G5RenderCache` 仍是一项 CTest，原生平台并行运行既有四个独立变换和预算组合，每组包含全部九种笔刷与版本，异常由调用端收集。未增加 1500 秒超时。

本地复跑需要仓库规定的工具链与锁定 SDK。以下命令在各自原生系统的仓库根目录运行。

```sh
# Linux，复用 PR 的无 Skia 构建和筛选
python3 -c 'from tools.ci.target_checks import linux; linux(["g5-linux"])'

# Windows，已激活 MSVC 14.51 x64 和 SDK 26100 的终端
python tools/setup_build_environment.py --core --semantic --target windows-x64-msvc-static --facts-output out/ci-facts.json --status
python tools/skia/fetch.py --profile tools/skia/profiles/r1-full-v1.json --lock r1-full-skia-sdk.lock.json --target windows-x64-d3d12 --variant release
python -c "from tools.ci import g5, target_checks; target_checks.ctests(g5.configure('win32'), g5.HEADLESS)"

# 有 Metal 的 Apple Silicon Mac
python3 tools/setup_build_environment.py --core --semantic --target macos-arm64 --facts-output out/ci-facts.json --status
python3 -m tools.ci.target_checks g5_apple
```

`target_checks.ctests` 编译清单中的驱动，使用同一条精确名称筛选表达式发现和运行用例。`checked_ctest.discover` 核对注册、驱动及禁用状态，CTest 使用 `--no-tests=error`，`checked_ctest.verify` 核对本次 JUnit 完成集合。报告分别位于 `out/{pr-runtime,g5-headless,g5-metal}/pr-targets.xml`。缺项、重名、跳过、失败及缺少回执均阻止通过。用 `python3 -m unittest tools.ci.test_g5 tools.ci.test_checked_ctest tools.ci.test_pr_no_mac` 复核门禁。

## 历史选择及信任边界

入口见 pr-gate.yml、tools/ci/{classify,impact,targets}.py。合并结果与受信 base 计划取并集，混改取并集，未知输入保守执行。旧 c0b5d08e 没有 pr_bundle.py，#274 仍走托管 Mac 及原受信 RN 下限。新主线移除常规 RN，保留本地 Demo。不要用当前 PR 证明本地机已接单。

|检查|执行地与依赖|
|---|---|
|纯 Web、WASM、WebGL、安装包、真实 Chrome、协议及普通 MCP 包会话|GitHub Ubuntu 24.04，sdk / SDK web 生产一次，独立 MCP 使用相同 ID 与摘要|
|独立 Demo 服务启动、监听、响应和关闭|web_server 在 Ubuntu 消费同轮 ZIP。含 Headless 时由 Ubuntu 生产者直接安装并验证，Mac 核对该步骤和交接身份|
|managed-web-races、W6 Web Demo|portable_web.py 在 Ubuntu 用真实服务、Node 和 Chrome，竞态测试不需要 Apple。项目往返只传浏览器导出的文件，Mac 恢复原字节后经原生入口验证对象与三个资源|
|CLI POSIX 选择与生成检查|cli-posix 在 Linux 执行，保留 Windows 和 Darwin 二进制、安装及 CTest|
|Apple ABI、模拟器、Metal、渲染、原生安装与 Darwin 主机|符合 targets.bundle_roles 白名单的组合可申请受信池，任务名过长或未覆盖的组合保留托管|
|W5 实时浏览器、Headless 服务和网关、W6 managed 会话、原生读写、恢复及图像比较|保留一个托管 Mac。依赖真实 macOS framework、同机子进程、实时连接和一次性测试副本签名。Linux 单向文件无法替代这些断言|

本地沙箱禁止监听、访问签名服务及使用主机 Chrome。现有 Headless 消费还依赖原始构建与安装证明，未建立能跨机交付的公开无签名安装白名单。因此含 Headless 的组合 **整体仍走托管 Mac**，没有向外传递原生目录，也没有放宽沙箱。纯 Linux 路径在新基线不等 Mac，混改按上述并集。普通 MCP 与涉及原生服务的 MCP 要分开判断。

local-first 只表达偏好。合入后还须已有 AXIOM_APPLE_POOL=reviewed-existing-v1、许可策略、同仓受信操作者、AXIOM_APPLE_REVIEW 精确 base:head、当前 main 和首次尝试。外部或未授权走托管。受信主线控制器独立派发一次，默认池共享队列，检查 group 1 的 490/02 或 666/03-Gin。保留指定机器和托管策略。父代理不持写权限。运行、工作流来源、job、尝试、机器、双亲、树、所选角色、制品 ID、ZIP 和 bundle.json 摘要在父侧复核。300 秒仍未接单才请求取消子运行，必须确认取消、零步骤且无机器后才能回退。接单失败、重复、过期、父被替代及不明结果均不得换机放行。父子 ID 分列，正式 pr-gate 仍为唯一门禁。

## 传输、失败与保留

[清单](artifact-inventory.tsv)按 YAML 调用点列出 55 上传、18 下载及自定义路径，矩阵按声明计一次，保留期单位天。PR 高频传输固定 upload v7、download v8，使用库自带有限重试（Twirp 默认至多五次，等待上限 120 秒，下载内部重试间隔 5 秒），不套第二层 Action。自定义只读交接对超时、断连、408、429、500/502/503/504 等待 10/30/90 秒，遵守 Retry-After，超过单次预算即失败。授权、缺件、冲突和校验错误不重试。Web 和 JNI 先隔离下载，再检查源与摘要，JNI 两个 ABI 齐全才交付。

Mac 上传凭据由 pr_evidence.py 绑定作业、轮次、提交、树、随机标识与文件摘要。仅上传步骤允许暂存失败，回执不明必须唯一定位并核实完整归档与内部文件，再次查询确认未替换。其余无法独立核实的上传失败关闭，禁止盲重传。正式交付、依赖供应及加密交换保持原重试和恢复机制，不重做外部副作用。

独立矩阵不因兄弟失败取消。Mac 保留安装和实时消费依赖，调度器收齐独立链错误。前置失败导致无法汇合时，仅对未启动的 iOS 切片做诊断，不生成汇合成功回执。缺失、空集、失败或取消仍阻止通过。

[旧轮样本](https://github.com/Mostorm-Labs/axiom/actions/runs/52096470228)已取消，仅按已产生的制品计。JNI 包保留 11,700,430 和 11,792,574 B，内含证据时少两次重复上传共 2,694 B。旧基线 RNW 日志 31,509 B 从 14 天改 1 天，每轮少 409,617 B·天，新基线已无此项。跨机、排错、交付和恢复仍保留，不删除存量。项目往返新增 1 天制品，实测 16,630,003 B 中 16,437,364 B 为仓库相同字体，按偏移和摘要恢复，剩余 192,675 B，zlib 6 约 80,921 B，实际 ZIP 另有开销。该组合净传输可能增加。

## 样本、验证和回退

[#268 Mac](https://github.com/Mostorm-Labs/axiom/actions/runs/52064756006/job/160986089906) 第 16–19 步安装 6、服务 2、npm 构建 2、原生联测 168 秒，随后联合检查 574 秒。[Web](https://github.com/Mostorm-Labs/axiom/actions/runs/52096470228/job/161087644014) Chrome 探测 9 秒、组合构建消费 442 秒，[MCP](https://github.com/Mostorm-Labs/axiom/actions/runs/52096470228/job/161090608551) 联测 18 秒。旧轮 Mac 曾等 15 分 14 秒零步骤取消。没有将并行机器时间当作关键路径节省。新调度、传输故障及竞态为离线模拟。复用历史匹配 Web 包在开发 Mac 实跑真实 Chrome 导出约 11.6 秒、竞态两例约 5.2 秒和服务检查，未在本地冒充 Ubuntu 或验证新线上调度。

常规 PR 仍校验受信 base 下限，CI 分类代码发生变化时运行分类器单元测试；历史 PR 全量回放不在 PR 分类或门禁中执行。需要时在 Actions 的 **CI Boundary Contract** 中选择目标分支和 `mode=replay` 并手动运行（默认 `static` 只做边界检查），任务使用 main 的受信历史清单；失败会显示为该手动任务失败，不阻塞 PR，也没有定时触发。

本地回放需先获取包含历史合并提交的完整仓库，并确保 `origin/main` 是希望采用的受信基线：

```bash
trusted=$(mktemp -d)
git archive origin/main tools/ci/policy/history.tsv | tar -x -C "$trusted"
python3 -m unittest tools.ci.manual_replay_tests
python3 tools/ci/impact.py --replay --trusted-history "$trusted/tools/ci/policy/history.tsv" > /tmp/axiom-pr-history.jsonl
```

退出码非零表示历史计划、基线覆盖或来源证据不一致；输出的 JSONL 包含每个成功回放的结果。分类器单元测试可用 `python3 -m unittest discover -s tools/ci`，路由测试可用 `node --test .github/routing/*.test.cjs`。回退按提交逆序还原工作流与配套选择器、证据和测试，保留原门禁并重新验证。无需调整线上变量、删除历史制品或重跑旧轮。Home 审核与切换顺序见 [Registry pin handoff](verification-guards.md#registry-pin-handoff)。
