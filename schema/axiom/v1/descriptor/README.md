# Descriptor baselines

`descriptor.lock.pb` and its SHA-256 retain the historical G1 reconciliation and
Golden inputs. Historical verifiers and evidence continue to consume those exact
bytes; this alignment does not supersede their records.

`descriptor.current.pb` and its SHA-256 lock the current complete `.proto` tree,
generated with the published Semantic SDK's host `protoc` 36.0. Current source
reproducibility and CI compare against this artifact, while validating both hashes
and the historical reconciliation contract separately.

The current artifact first records the resource-manifest schema already introduced
by commit `4bef9d6e` (FC-00X), without modifying any proto definition:

- `OperationPayload.update_resource_manifest` at tag 16 and its three carriers.
- `DocumentSnapshot` resource/recovery fields at tags 4–10 and eight new resource,
  metadata and recovery carrier messages.

All previous messages, fields and enums are preserved, including RichText. The
additive boundary is checked by `test_current_semantic_descriptor.py`. This is a
source baseline alignment, not a new wire release or an acceptance declaration.

To verify using resolver-emitted `AXIOM_PROTOC`:

```powershell
python verification/tools/validate_semantic_contract.py --root . --protoc $env:AXIOM_PROTOC
python -m unittest verification.tests.test_current_semantic_descriptor
```

Neither artifact is refreshed automatically by validation. Intentional future
schema changes require an explicit diff and baseline update in their own scope.

The user-accepted Table/1 extension (`docs/planning/sdk/table-v1-contract.json`)
adds `table.proto`, ObjectContent tag 13 and OperationPayload tag 20 to the current
artifact. The historical lock and independently accepted FC08 descriptor remain
unchanged. Verification preserves every historical field/enum and limits the
additive delta to the explicitly accepted background/Table extensions.

The current descriptor also records the existing curved connector route and
endpoint decorations from `5d1802330`, plus the compact brush config v3 width
ratios (tags 31 and 32). The historical descriptor and FC08 artifact are unchanged.

The local shape-kind extension adds `SetShapeKindOp` and the `OperationPayload`
oneof arm at tag 21. Its compatibility boundary is described in
`docs/planning/sdk/shape-kind-semantic-v1.md`: older operation readers reject
the new arm. The historical descriptor and FC08 artifact remain unchanged.

The [retained shape paint extension](../registry/retained_shape_paint_v1.yaml)
adds field 1 to `NoFill` and fields 1 and 2 to `NoStroke`. Empty messages
retain their original encoding. Only the current descriptor and generated
protocol package include the new fields.
