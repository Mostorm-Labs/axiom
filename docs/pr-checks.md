# PR 检查范围与耗时口径

每次 PR 更新运行 classify 和固定的 pr-gate。分类器按合并基点至 PR head 的文件路径取并集，重命名检查新旧路径，删除按原路径。Git 差异失败、两次路径集合不一致、数量与事件不符、空差异或未知顶层路径均选全量。分类任务本身失败也不能放行。汇总要求每个选中任务成功，缺失、取消、失败和跳过都会阻断。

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
| 工具链和工作流 | 共用覆盖加基础设施，涉及生产器时加对应合同，路由与门禁本身全选 |

具体路径见 tools/ci/classify.py。iOS 沿用既有设备和模拟器选择，Android 两个 ABI。RN 合同测试不代表真实设备交互或发布资格。main、正式 SDK、专用真机与 soak 继续按原工作流执行。PR 不产生发布身份。

## 对照

[PR 205 的检查](https://github.com/Mostorm-Labs/axiom/actions/runs/51309210963) 实测最终成功 20 项，含第二次尝试总计 35 分 05 秒。第一次 Windows SDK 排队 12 秒，执行 22 分 14 秒。按相同文件清单离线重放，新规则预计 7 项，包括分类、RN、Live、Web SDK、Windows SDK、Windows 适配器和汇总。减少 13 个任务并不等于墙钟时间缩短 65%。Windows 编译仍可能超过 5–10 分钟目标，新规则在该历史提交上的实际排队和执行时间未知。

计时按单次 attempt 的 job started_at 减 created_at 和 completed_at 减 started_at 计算。总时长按 run 创建到完成计算，包含依赖等待和重试，不累加并行任务。路由自身改动需要全量验证，不能当作普通 PR 的耗时样本。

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
| 分类器、PR 汇总实现及 pr-gate.yml | 全量，含 mac_host |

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
托管 Mac 排队仍可能超过 5–10 分钟。修改分类器自身的 PR 必须全量验证。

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
