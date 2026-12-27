# W18 private owner acceptance

This profile uses the shared v4 `design-state-v1` capability, the existing
Operation codec and the private Session packet reservation. It adds no SDK
command, package export, capability bit or independent state owner.

The entry point in `runtime/interaction/src/first_component_intent.hpp` is
synchronous on the owner thread. Only an open, permitted, empty owner with a
bound operation namespace, an empty resource manifest and an attached Session
can commit. Pass the production builder. A returned receipt identifies the
accepted creation operation, definition, source Shape/1, live instance and
mapped occurrence. The stamp concerns the local commit only. Data durability
and sync are separate.

For instance reads, capture a current view on that owner. Pass its document
and generation, the live instance ID, the full path
`{{ids.definition, ids.source}}` and `ids.materialized` to
`readInstanceFillColor`. After checkpoint restore, read the mapping from the
restored instance in a fresh view. A checkpoint supplies no accepted ledger,
History, or editing credentials.

The source can have opacity and a whole solid or absent fill. A linked edit
requires the creation receipt and a fresh view. The private commands cover
source opacity, explicit instance opacity, clear, and detach. Equal SET
retains an override. Clear retires its identity. Detach preserves the root as
a Group and the resolved Shape as its child, with both IDs retained. The
owner verifies the exact migration before publication. Only the first edit
supports one undo and one redo. Later edits record History but inverse
chains and reattachment remain closed. Mixed Frame, text, variable and
resource-bearing graphs are outside this profile.

## Current-tree tests

Use a native Release build with testing, Render, Skia headless, Semantic and
Protobuf enabled. Build the matching targets in one Ninja tree and use
`ctest --test-dir <build> --output-on-failure` with the desired test names.

- `merge_component_reservation_session` covers token contention, owner
  reentry, six interrupted publication stages, retry, linked propagation,
  override checkpoint restore, detach, scene recovery and detached reopen.
- `InkV2NativeSession` covers first Frame regression, styled instance reads,
  stale inputs, actual snapshot capture, capability rejection, fresh owner
  restore, four tombstones and first-edit compensation.
- `merge_first_component_runtime_gate` and `merge_component_write_rejection`
  exercise rejection through the external path.
- `merge_component_detach_fixture` links the checked-out fixture and Semantic
  owner. This target makes no claim about historical fixture bytes.
