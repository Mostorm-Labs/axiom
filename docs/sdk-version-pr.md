# 一个 SDK 版本，一个 PR

一次发版指令由负责人跟进至验收。负责人记录版本、范围和批准人，创建同仓
`release/vX.Y.Z` 到 `main` 的 PR，标题严格为 `Axiom SDK vX.Y.Z`。
使用普通双亲 merge，禁用 squash、rebase 和自动合并。本文档或工具变更的普通
PR 不申请发版。合入本身没有发布触发器。

## 受测候选

* 按 [版本规则](../sdk/VERSIONING.md) 同步声明、包和锁文件，保留本地 Build 0。
  版本 PR 在同一提交更新受保护标签匹配、当轮随机交接槽名、三个环境名及对应测试。
  不携带密钥、受信摘要或授权。Web 和 Protocol 是私仓双包。RN、RNW 仅本地
  Demo，原生 SDK 独立交付。签名例外不得从旧版自动继承。
* PR 侧使用现有 PR checks。版本变更即使完全可复现也选入版本、发布契约、Web、
  Protocol、Windows、Android 和 Apple 验证。临时产物不进入发布。普通 PR 按影响路由。
  失败在原 PR 修复并推新 head。基线变化也重新验证，记录最新完整 verify run、
  有序 base/head、合成 merge SHA 和 tree。元数据复用、草稿和旧 run 不能签发。
* 独立协作者在最终 head 批准，处理所有阻塞审查，负责人按精确 head 合并。
  记录实际 main 双亲和 tree。任一身份变化停止。签发前与标签验签后均核实
  PR 来源、审批、运行、预检步骤和树。PR 不持有环境、签章、打标签、发布或通知权限。
  仓库侧须另行限制密钥和工作流修改权限，不能靠 PR 自证权限。

## 受信交接

只在独立审定的控制检出中操作。先核对工具变更的审核记录、实际 main 合入 SHA、
受测树与主线包含关系。未获得该证据不得将 PR head、PR 输出或待发树的自报值作为
授权。先由管理员按新版本授权设置精确标签创建限制、禁止更新和删除，按
`registry_receipt.check_controls` 核对当轮 release、verify、transfer 环境和交接范围。
受限环境后缀为去点版本，仅允许对应 tag，禁止管理员绕过，遇到名称碰撞即停。

从受信检出读取同仓 Git 对象，传入已审工具合入点、实际版本合入点、合成提交及
PR checks run ID。使用完整 SHA，工作区不得从 PR 加载模块。以下命令默认只核对。

```sh
python3 -m tools.release.trusted_pin --reviewed "$TOOLS_MERGE" --target "$MAIN_MERGE" \
  --tag "$TAG" --tested "$TEST_MERGE" --checks "$CHECKS"
```

只在明确授权**首次创建**时附加 `--create-for "$TAG"`。独立对
`registry_receipt.py`、`registry_preflight.py`、`registry_reader.cjs` 按此顺序逐个计算
SHA-256，对拼接的三个二进制摘要再次计算 SHA-256。审定点、base、head 和实际树
必须一致。只允许在新版本受限 release 环境创建 `AXIOM_REGISTRY_TOOL_SHA256`，
随后按名回读并再次核环境。已有值不修改，任何漂移、缺失、读写不明、权限不明或
审批缺失均停止。已有变量变更须另行专项授权。受信检出不可在 CI 中运行创建命令。

签署人再从已核干净的实际 main 使用原 registry_receipt 签署入口，传相同的
`--tested-merge`、`--checks`，核对私仓坐标、当轮接收方和独立签名公钥。
仅经授权创建一次受保护 annotated tag。保留签署与验签分离、单次标签运行、
正式回归、同轮加密包、原主机清理证明和消费者验收。合成提交与真实合并
只复用同树同双亲的检查证明。重编须新 Build，禁止重跑旧发布或改写已发布身份。

## 断点与验收

1. Web 先回读 latest、完整性、安装和运行，再从同轮已验证包创建 GitHub 草稿、
   逐件核摘要后公开，交付 Protocol。写入不明立即停，禁止盲重试、覆盖、删标签
   或凭空补回执。未确认 Web 或草稿写入时保留原始运行和封包，转人工对账。
2. 仅 Protocol 缺失时，授权后使用现有 main Protocol-only 路径指定原始 run 和
   revision，复用其验收包。确认成功后用 main 的 SDK MosAPI delivery 输入原 tag
   和该次 `protocol_receipt`。校验明确绑定原 run、SHA 的成功步骤。若 main 已前移，
   停止并复核。普通自动事件不接收恢复参数。
3. 同标签串行。核实 GitHub 发布和 Protocol 成功后，按产品 659、目录 562、
   alpha/optional 检查唯一记录与八件附件。重新进入时只复用同 SHA、同清单摘要且
   已成功的部署回执，缺失项逐件补齐。pending、重复记录、状态倒退或摘要漂移停写。
   企微在更新回读一致后发送，核业务成功码并持久化唯一成功回执。明确拒绝可重试，
   结果未知先人工核对。归档原始链接、版本、Build、SHA、摘要和回执，不保存凭据。
