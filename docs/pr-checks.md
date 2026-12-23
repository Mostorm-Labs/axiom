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
