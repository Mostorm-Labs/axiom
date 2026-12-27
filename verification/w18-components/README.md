# W18 component acceptance plan

Status: **prepared, not executed**. The component schema, operation and public
commands are awaiting the shared authority task. This file describes acceptance
scenarios and requirements for that task; it does not allocate wire fields,
define an ABI, approve a schema, or claim an implementation exists. The symbolic
names below are test labels, not prescribed API or serialization names.

The standalone `runtime/semantic/tests/component_reference_graph_test.cpp`
checks a transient graph validator for cycles, missing references, duplicate and
zero IDs, repeated edges, budgets and depth. It is not yet wired into the canonical
operation path and is not a component SDK acceptance result. From the repository
root it can be compiled and run without shared build artifacts:

```sh
mkdir -p out/w18-tmp
clang++ -std=c++20 -Wall -Wextra -Wpedantic -Werror \
  -Iruntime/semantic/include -Iruntime/foundation/include \
  runtime/semantic/tests/component_reference_graph_test.cpp \
  -o out/w18-tmp/component-reference-graph-test
out/w18-tmp/component-reference-graph-test
```

`shared_model_comparison_test.cpp` is a separate, standalone value-model
comparison against local Git object
`0365f25e814cf7d9e8534f54540f83dc66cb338b`. It stages that commit's candidate
header only in a private temporary include directory; it is not registered as a
production test and does not claim an OperationEngine, codec, persistence,
undo, detach or SDK pass. The candidate changes no other semantic/foundation
headers relative to this worktree's `a127f7c4` base. To reproduce from this
revision:

```sh
mkdir -p out/w18-model-compare/include/canvas/semantic
git show 0365f25e814cf7d9e8534f54540f83dc66cb338b:runtime/semantic/include/canvas/semantic/design_state.hpp > out/w18-model-compare/include/canvas/semantic/design_state.hpp
clang++ -std=c++20 -Wall -Wextra -Wpedantic -Werror \
  -Iout/w18-model-compare/include -Iruntime/semantic/include \
  -Iruntime/foundation/include verification/w18-components/shared_model_comparison_test.cpp \
  -o out/w18-model-compare/compare
out/w18-model-compare/compare
```

The comparison distinguishes repeated nested paths, explicit equal overrides,
clear-as-removal and masks as values, and checks the separate reference graph
helper. It also statically establishes that the candidate's `ObjectContent`
does not accept component instances or frames: actual nested source traversal,
instance object transitions and detach cannot yet be represented or tested.
The candidate value types permit invalid states and do not themselves enforce
path, target, cycle, mapping or reference constraints.

The shared owner subsequently proposed rejecting detach while a mask remains,
allowing clear and detach together only with full before/after validation;
same-depth whole-property and color-subtarget overrides conflict. Deeper color
overrides affect only that color, and `NoFill`/`NoStroke` have no color target.
The test's path comparator exercises the proposed unsigned-byte ordering and
shorter-prefix rule. These decisions still require their shared implementation
and real integration tests; the comparison does not enforce them.

`component_document_graph.hpp/.cpp` is a **partial, fail-closed** read-only
document graph preflight for shared candidate `938dbfcf9c30ff4654c9e7083c537ec385a9d202`.
It checks definition identity and root/parent closure, reference cycles and
depth, expanded paths, unique mapped IDs, bounded counts and mask structure.
Linked mapping identities cannot collide with any live record. Structurally
passing inputs always return `kCrossDomainNeedsValidation`, not admission.
The detach transition helper checks materialized-ID transfer, unchanged
unrelated live objects, mask clear declarations, and relocation of nested
linked mappings; it reports the same needs-validation status for a candidate.
Its mask list is a caller assertion, not proof of an explicit clear in the
operation. Nor does it compare the preimage with the store, prove its inverse,
or validate transferred values and bindings. The shared transaction owner must
establish those facts and enforce atomic commit and inverse history.

The preflight does not validate leaf values, parent kind/order, override types
or conflicts, cross-domain references, provenance, resource references,
historical ID reuse, or correct expanded placement and authored content after
detach. It cannot prove that a passing candidate is admissible; semantic and
cross-domain owners must validate the whole target graph. This code is not
integrated into the shared engine.

`component_expansion_candidate.hpp/.cpp` builds a structural, untrusted
candidate from the candidate `938dbfcf9c30ff4654c9e7083c537ec385a9d202` value
types. It copies source records in preorder with outer instance identity, full
path, mapping ID and derived parent ID; nested instances remain boundaries.
It applies outer and nested source masks and verifies sibling order. It rejects
malformed graphs, unavailable mappings, invalid order and depth/node limits
with no nodes in the result. `kNeedsResolution` is deliberately not success or
admission: the candidate has no owner-bound document/generation/resource fence,
no cross-domain validation, no resolved overrides or variable values and no
materialized Frame constraint remapping. Do not pass it to W17, render it, or
expose it as an SDK response. A synchronous owner-borrowed view must
establish document/generation/resource identity and freshness across the full
resolution; W19 must resolve values before W17 can consume the final input.

`maskedChildren` carries only actual direct masked children of visible parents,
in the same preorder as the source traversal, with outer instance, direct
materialized parent and full child path. A masked ancestor suppresses its
descendant evidence because those parents are not visible. Multiple applicable
mask actions for the same child yield one evidence item, and missing mappings
reject rather than becoming inferred masks. `component_expansion_frame_test.cpp`
links the actual W17 `259d15a7b6f73f5257ac01f57c3d497ca9388f2c` proposal and
converts these evidence values into its corresponding input type.

`component_expansion_owner.hpp/.cpp` wraps the structural candidate with the
owner-bound read view and real `CanvasEditingRuntime::ownsSemanticReadView`
interface from shared commit `35878c8d0f8df1327ca1d85b0d1971cbaa6d88a7`.
The caller supplies the actual owner and its synchronous borrowed view. The
wrapper checks `isCurrent` and owner identity before, during and after capture,
and copies the document ID, generation, resource epoch and manifest revision.
The shared `isCurrent` also checks the manifest pointer and revision. The view
must not outlive the owner or cross a mutation.
This establishes neither cross-domain approval nor resource readiness: the
result remains `kNeedsResolution` and cannot be sent to the layout solver. Its
standalone owner-view test uses an isolated friend fixture, not a production
Runtime or an SDK consumer; same-document, same-generation foreign owners are
rejected by the fixture test. The wrapper was separately compiled against the
actual Runtime header from the exact shared Git object. A caller must retain a
valid owner and recheck its view across all later processing. Composition's
resource-publication invalidation and real Runtime tests belong to the shared
owner and have not been independently verified here. External providers and text
services have no established same-owner readiness proof.

For its independent structural test, stage the candidate headers as described
below, then compile and link `runtime/semantic/src/component_document_graph.cpp`,
`runtime/semantic/src/component_expansion_candidate.cpp` and
`runtime/semantic/tests/component_expansion_candidate_test.cpp` in the private
build directory. This is not real Runtime or SDK acceptance.

For isolated comparison, stage the candidate headers with `git archive` into a
private build directory and compile `runtime/semantic/src/component_document_graph.cpp`
and `runtime/semantic/tests/component_document_graph_test.cpp` with that directory's
semantic and foundation includes before this worktree's semantic include.

## Ownership and test boundary

The canonical document and its OperationEngine must own any persistent reference,
mapping and override state. Runtime editing and history must use that same owner;
Session and SDKs transport values and receipts, not another copy of the document.
Use public SDK calls against a matching real Native SDK and a matching Web JS/WASM
package built from the same revision. Exercise the real checkpoint/restore path.
Do not count a mock, a skipped test, a Scene JSON export that rejects nested
objects, or a source-only test as either consumer pass. Follow the isolated build,
temporary directory and browser rules in the repository instructions.

`verification/w16-batch` contains useful real-consumer and checkpoint harnesses.
Its current group supports root shape inserts and transforms only: extending
component operations into that group requires an explicit shared contract and
implementation; acceptance cannot assume unsupported group membership. Fresh
complete SDK bases are required after mutations and restore. Undo/redo applies to
the live Runtime; existing JS contract explicitly says History is not restored.
Runtime commit, presentation, local durability and cloud acknowledgement remain
distinct. Tests must check the receipt appropriate to each operation and must not
infer durability from a commit.

## Canonical identity and mapping requirements for the shared contract

These are minimum needs to resolve, not a proposed wire representation:

- Identify the document, definition, instance and each relevant source and
  materialized descendant without truncation or ambiguity. Existing object IDs
  are nonzero 128-bit values, transported as 32 lowercase hexadecimal digits;
  use the existing canonical identity allocation and full owner/basis stamps.
  Specify explicitly whether definition or instance IDs are object IDs or another
  identity and their scope, lifetime and collision handling.
- Persist or deterministically recover a one-to-one correspondence for each
  addressable source descendant within each instance. The key must disambiguate
  repeated use of the same nested definition and sibling instances; object order,
  display names and transient pointers are insufficient. Existing IDs must remain
  stable across supported edits and checkpoint reopen. Specify identities for
  newly added, removed, reordered and restored descendants and whether detached
  descendants retain their IDs. Do not silently reuse an old ID for a new object.
- Represent override **presence** independently from its value, including an
  explicit value equal to the current definition value, explicit defaults and
  clearing an override. Address overrides by stable instance/descendant identity
  and a schema-authorized field or subfield. Specify inheritance granularity,
  conflict rules and behavior when the source field or descendant disappears.
- Specify reference validation for missing, deleted, foreign-document, wrong-kind
  and stale identities, and graph traversal for direct and indirect cycles. Define
  deterministic diagnostics and whether invalid references are rejected at commit,
  retained as diagnosable state, or rejected at decode; never silently bind to an
  unrelated object. For any accepted failure mode, define atomicity and recovery.
- Define operation payloads, preconditions, atomic propagation, snapshot encoding,
  compatibility/capability negotiation, old-document migration and unknown-version
  behavior. Specify invertible history for references and override presence, with
  conflict handling; a state change spread over partially committed operations is
  not an atomic update. The semantic operation stream and snapshot must agree on
  identity and state. No SDK-local persistent side table is sufficient.
- Coordinate the precedence and addresses for W17 layout and W19 variable-bound
  values, including whether authored bindings or evaluated values are inherited
  and overridden. Do not make an evaluated layout or theme result a second canonical
  owner. W20 needs a documented value-based, permission-checked public way to
  inspect and invoke the approved component operations without private imports.

## Acceptance scenarios

For each scenario use a fresh document unless stated otherwise. A definition `D`
has a root and two addressable descendants `A` and `B`; `A` has two independently
patchable, distinct non-default fields `p=10` and `q=20`. Instances `I1` and `I2`
have distinct descendants `A1`, `A2`. Values and fields are conceptual; choose
real supported fields after the contract is fixed. Record the complete IDs and
the real SDK receipts, and compare canonical/readback values, not just pixels.

| ID | Steps | Required observation |
| --- | --- | --- |
| C01 | Define `D`, create `I1` and `I2`, inspect their mappings. | Definition and instances are identifiable; corresponding descendants are distinct, map to the correct source, and initially inherit `p=10, q=20`. |
| C02 | Change `D.A.p` to 11 and `D.A.q` to 21. | Both instance descendants receive both changes, with stable pre-existing IDs and no change to an unrelated object. |
| C03 | Set explicit `I1.A.p=30`; then change source `p=12` and `q=22`. | `I1.A` remains `p=30` but inherits `q=22`; `I2.A` is `p=12, q=22`; override presence identifies only the intended field. |
| C04 | Explicitly set `I1.A.p` to the current source value 10, then change source `p` to 11. | Explicit override remains present and `I1.A.p` stays 10; equality to the old source value does not erase override intent. |
| C05 | Clear `I1.A.p` override after C03; change source `p` again. | Clearing restores inheritance immediately from the current source, and subsequent source edits propagate. Other overrides remain intact. |
| C06 | Nest a definition and instantiate its enclosing definition twice; modify a leaf in the nested source and override that leaf in just one nested occurrence. | Propagation reaches unoverridden deep descendants only. Separate occurrences and sibling instances have distinct stable mappings; editing one does not redirect another. |
| C07 | Add, reorder and, if supported, delete a source descendant after instances exist; undo/redo each change. | Supported changes propagate atomically with stable IDs for unaffected descendants. Mapping for new or restored descendants follows the approved contract; removed references are diagnosed or rejected according to that contract, never silently rebound. |
| C08 | Detach an instance containing an override and nested descendants; then edit source and detached objects independently. | Detached appearance and content at detach time are retained; later edits in either direction do not propagate. Other linked instances continue to update. Identity behavior follows the approved detach contract. |
| C09 | Attempt direct self-reference and a multi-definition indirect cycle. | Either the creating operation is rejected with a diagnosable cycle and no partial state/history, or the approved import/decode policy reports the cycle without traversal looping. Exercise both paths if supported. |
| C10 | Test a missing source ID, deleted source, wrong-kind ID and foreign document ID via every applicable ingress; include malformed or unknown-version persisted data if the approved format allows testing it. | Deterministic diagnostic or rejection identifies the failure. No silent substitution, partial commit, crash, or unbounded traversal; check basis and history for unchanged state on rejection. |
| C11 | Commit definition edit affecting multiple instances, override set/clear, create and detach; undo and redo each as separate user intents. | Each undo/redo restores all affected values, mappings and override **presence** together; unrelated interleaved edits survive or the history operation rejects atomically under its conflict policy. |
| C12 | Checkpoint a linked nested document with both inherited and explicit-equal overrides. Destroy the owner, reopen with the real SDK, read a fresh basis, and edit source. | Definition/instance/source mapping and explicit overrides survive reopening; only unoverridden fields update. Do not expect prior in-memory History or group receipts to survive. |
| C13 | Restore an old valid document with no component state and edit/save/reopen it. Also inspect a new component document with an older consumer according to compatibility policy. | Old content retains meaning and edits normally. Unsupported new capabilities fail closed or follow the approved compatibility contract, never silently lose links or overrides. |
| C14 | Use stale and foreign bases, invalid IDs, denied write authorization and revoked/regranted authorization for component mutations. | Requests reject at the documented boundary without changing canonical state; read/write authorization and full identity stamps are checked, and an ID alone grants no authority. |
| C15 | If component preview or W16 grouping is explicitly supported, test prepare/cancel, duplicate batch, rejection and interleaved edit using the real command. | Preview does not write an Operation, History item or commit receipt. Each supported batch has the documented atomicity and history semantics; unsupported requests reject rather than fall back. A lost response is reconciled with a fresh read, not blindly replayed. |
| C16 | Combine a component with an approved W17 layout and W19 binding, if those features have been integrated. Override one supported authored input, update the source and detach. | Inheritance, override presence, binding and layout resolve according to the jointly approved precedence; no owner duplicates evaluated values. Check both SDK implementations. |

Each test run must identify exact source revision, build/package identity and
target platform. Report Native and Web separately, including any unimplemented
scenario and environmental limits. These scenarios are prospective until real
tests exercise the approved implementation.

## Prepared reusable tests

`component-acceptance.mjs` exports `registerComponentAcceptance(test, open)`.
It is intentionally not registered or counted as a passing test until there are
real Native and Web drivers for the approved API. Each driver is a test-only
translation to actual public SDK calls; it must not simulate component behavior
or store reference/override state as a substitute for SDK readback. The driver
must fail on missing commands, feature negotiation or unsupported cases. It may
track test labels and the detached child identity returned by the real SDK.

`open()` creates a fresh Runtime and returns a driver with these methods:

- `createFixture()` creates `D`, its source child and two linked instances via
  actual commands and returns `{definition, source, i1, i2, a1, a2}`. `source`,
  `a1`, `a2` are canonical object IDs. Select two suitable independent authored
  fields for conceptual `p` and `q`, with values 10 and 20 and the requested
  subsequent values; map those values losslessly to real supported values.
- `sourceOf(instance, child)` reads the corresponding source ID through the
  approved public capability. `readFields(child)` reads authored/effective values
  and override presence and returns `{p, q, pOverridden}`. For an independent
  detached object, `pOverridden` is false because there is no active link.
- `setSource({p?, q?})`, `setOverride(child, field, value)` and
  `clearOverride(child, field)` submit one user intent apiece and await actual
  commit outcomes. They use fresh bases as required by the approved commands.
- `detach(instance, child)` returns the detached child's actual identity;
  `detachedChild(instance, child)` resolves that identity after redo. If the
  approved contract changes identities, the driver translates the test labels
  using actual command results, not fabricated component state.
- `undo()`, `redo()`, `reopen()` and `close()` call the real SDK lifecycle.
  `reopen()` captures a real checkpoint, closes the old owner, restores a new
  owner and obtains a fresh basis. It must not reconstruct the document from a
  test-side cache.

These three tests cover a subset of C01–C05, C08, C11 and C12. They do not
replace C06–C10 or C13–C16; write the remaining real-consumer tests when their
operation, diagnostic and compatibility contracts are known.
