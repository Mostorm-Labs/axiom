# Verification evidence（reserved）

Evidence 必须绑定 commit、平台/设备、工具链、corpus/schema 版本、结果和 artifact SHA-256。
本目录保留当前验证使用的记录，不替代 `docs/quality/evidence/` 中的 Gate Evidence 索引。

[历史资料索引](../../docs/history/README.md) 列出从 `405199703` 导出的阶段记录、执行工具和原始路径，包含离线恢复及完整性校验命令。

历史性能运行、Aegis 结果、旧 SDK 构建包及对应的回放测试保存在
`135bc2a7f2cab58d2f68441c99811ac10a52242b` 的 Git 树中。复查历史结果时使用该版本。
新生成的运行记录和构建包放在已忽略的 `out/`。

FC-08 的早期编写样本和一次性空间清理记录归档在提交
`405199703e4e0a8d544e17b0e26e7b65a1fd21d8`。需要复查时可以在仓库根目录导出，
无需覆盖当前验证集。

```sh
git archive --format=zip -o /tmp/axiom-fc08-authoring.zip \
  405199703e4e0a8d544e17b0e26e7b65a1fd21d8 \
  .aegis/materialized/FC-08/attempts/v0.2-obs01 \
  .aegis/materialized/FC-08/attempts/v0.2-obs01-corpus-final \
  .aegis/materialized/FC-08/attempts/v0.2-obs01-corpus-reviewed \
  .aegis/materialized/FC-08/attempts/v0.2-obs01-corpus-audited \
  .aegis/cleanup/space-20261113/summary.json
```

当前验证依赖的 `corpus-bound`、回归样本、两套 `control-remediation` 和
`.aegis/results` 保留在工作树中。
