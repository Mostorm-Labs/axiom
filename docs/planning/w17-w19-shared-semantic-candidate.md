# W17–W19 shared semantic candidate

**DRAFT FOR DECISION — not authority, not approval, not evidence.** Base:
`a127f7c4fc8d599359de903e393e34b6793e5220`. This document allocates nothing
and authorizes no implementation. Exact numeric assignments and all behavior
below are a single proposed bundle; recheck against the integration head before
approval or generation. The three domain teams own feature behavior and tests;
the shared lane owns schema, codec, atomicity and consistency across them.

Historical context: decision e2006 subsequently authorized a repository-scoped
execution contract on the Table precedent. Its current technical decisions are
recorded in [design-state-v1-contract.md](sdk/design-state-v1-contract.md). The
unresolved-decision list below describes the earlier candidate review, not a
new approval requirement or an assertion that Notion was changed.

## Authority and scope

`docs/notion/manifest.yaml` makes Notion the living authority, lists the G1
object-kind/version and operation closures as current semantic freeze, forbids
implementation agents from editing frozen authority, and requires refreeze for
architecture conflicts. `docs/notion/README.md` requires a new source snapshot,
manifest update, and affected materialization/evidence rerun after governance
resolution. `objectkind-version-registry-v1-release-v0.1.md` fixes Group/1 as
empty and rejects unknown kind/version. The G1 closure gate's approval token is
limited to its named scope and is not approval for these features. The repo also
contains accepted scoped extensions: `docs/planning/sdk/table-v1-contract.json`
records explicit acceptance of actual Table design, numbered carriers and
behavior. General W17–W20 authorization does not establish equivalent acceptance
of this candidate or permit fabricating a Notion publication. The coordinator
must determine whether a similarly explicit repository-scoped execution contract
is sufficient for this work or governance requires a Notion refreeze first. No
external writes are requested here.

Existing ownership remains Shell → SDK transport → shared Runtime commands and
History → OperationEngine → canonical semantic document → derived scene/layout.
Storage and synchronization remain external. SDK DTOs are future transport only;
do not expose owners, invent a second store or equate admission, commit,
durability and presentation. `js-v1-contract.md`, `windows-consumer-v1.md` and
`shell-axis-preview-contract.md` remain consumer boundary inputs, not authority
for a new semantic format.

## Proposed wire envelope and collision audit

The following are tentative and apply only at the base revision:

| Namespace and path | Existing use / reserved check | Candidate |
| --- | --- | --- |
| `object.proto: ObjectContent.value` | 1–14 occupied; no `reserved` declaration in source tree | 15 `frame`, 16 `component_instance` |
| ObjectKind registry / Runtime | IDs 1–11 occupied (including Section 10, Table 11); separate compact-stroke and flowchart registries change versions of existing kinds | 12 Frame/1; 13 ComponentInstance/1 |
| `operation.proto: OperationPayload.payload` | 1–20 occupied, including background 19 despite its omission from `operation_registry_v1.yaml` | 21 `edit_design_state` |
| `snapshot.proto: DocumentSnapshot` | 1–11 occupied | 12 `design_state` |
| Snapshot capability | `SnapshotCapability` is uint16; bits 1–8192 used, `kCurrent=16383` | bit 16384 and requirement `design-state-v1` for the entire bundle; 32768 stays unassigned |

The audit searched `schema/axiom/v1/proto`, `sdk/protocol/proto` and
`schema/axiom/v1/registry` for reservations and domain names; no `reserved`
declarations were found. This is not a global allocation reservation or proof
against concurrent branches; check all other pending lanes before combining.
The object-kind registry is not complete implementation reality: Shape/4,
RichText versions and compact stroke are represented in other registries and
code. Conversely registry operation tag 19 is absent while proto and Runtime
use it. Reconcile those discrepancies explicitly in the approved scope; do not
reuse any apparently blank registry slot.

Propose `DocumentSnapshot.schema_version=4` whenever any design feature is
present, retaining the existing v3 manifest, recovery frontier and digest
contracts with an explicitly specified v4 digest that includes canonical design
state. No new content means old writers and old versions need not change. Current
`supportedSnapshotVersion` accepts 1–3 and existing preflight can reject an
unknown field before version checking; require rejection, not a specific error
stage. One bundle capability deliberately avoids exhausting the remaining uint16
bits, but requires all three feature decoders before opening a v4 design snapshot.
There is no inferred fallback or downgrade. Do not assert behavior for unrelated
third-party protobuf readers: an application that ignores unknown fields and
rewrites bytes can lose data.

## Candidate semantic contract

These are proposed acceptance clauses, not proof that the current carrier or
feature behavior already supports them. Each nested carrier needs explicit
edition-2024 presence, version=1, numeric ranges, hard limits, canonical ordering,
unknown field/enum rejection and duplicate-key rules before approval. New types
are in `schema/axiom/v1/proto/auditoryworks/axiom/v1/design_state.proto`,
imported by object, snapshot and operation without circular imports; implementation
may split messages into dependency-safe files while preserving the reviewed
descriptor. New message field numbers start at 1 in declaration order listed
below and cannot be finalized until the complete reviewed IDL exists.

* **W17 Frame/1.** Frame content owns fixed width/height, horizontal or vertical
  flow, four padding values, inter-child gap, main/cross alignment, sizing modes
  (fixed or hug for frame, fixed or fill for eligible child) and per-child layout
  constraints keyed by existing ObjectId. Its children use canonical Placement
  and OrderKey; Group/1 continues to be empty and has no inferred layout. Reject
  negative/nonfinite dimensions, spacing or constraints, illegal parent relations,
  conflicting fill/hug cycles and absent/duplicate children. Frame nesting resolves
  bottom-up intrinsic size and top-down placement. Store authored constraints,
  not platform-dependent shaped glyphs or derived positions. Text wraps to its
  resolved available width and invalidates ancestors on font, text or style edits.
  Cross-platform equivalence requires a separately approved numeric rounding,
  font-resource/fallback, line-break/shaping profile and tolerance or exact
  oracle; otherwise defer claiming matching geometry. Layout derived output must
  never silently write transforms or sizes back as extra canonical operations.
* **W18 definitions and instances.** DocumentId scopes globally unique nonzero
  Runtime-allocated Id128 DefinitionId and instance ObjectId. A definition is a
  stable ID plus revision and a canonical ordered source object tree with stable
  source ObjectIds; an instance references DefinitionId and stores stable mapping
  `(source path of DefinitionId/ObjectId pairs → instance-local Id128)` for
  nested instances, not array indexes or display names. Paths include every
  nested boundary; keys and allocated identities are unique. Overrides have
  stable ID, target source path and registered typed property/text range; their
  explicit set value is distinguishable from absence, and clear removes the
  override to reveal the inherited value (not a null/deletion). Separate
  explicit deletion/masking of a source child has its own tagged action, not a
  missing value. Definition edits preserve mappings for unchanged source paths;
  new paths get Runtime IDs. Reject duplicate IDs, unresolved or cross-document
  references, definition cycles, invalid paths and incompatible overrides. For
  removing a definition/source with live references, candidate v1 rejects unless
  the same atomic edit repairs/removes every dependent reference; no silent detach
  or dropping overrides. Undo restores the exact preimage and mapping identities.
* **W19 variables/themes.** Document state contains stable VariableId, ThemeId,
  binding ID and local-override ID, all nonzero Id128 scoped by DocumentId;
  Runtime allocates them. Variable records have explicit type (candidate v1:
  bool, finite number, RGBA color, UTF-8 string) and a typed default. Theme modes
  are stable IDs with at most one typed value per variable; active mode is
  persisted document state. Bindings target `(ObjectId or instance source path,
  registered property or stable text-range anchor)` and a matching VariableId.
  A local override is explicit set/clear with its own ID and typed literal; no
  implicit zero/empty fallback. Effective value candidate precedence is local
  override > binding's active theme value > variable default > authored target
  value when no binding; instance explicit override applies at the target as a
  local override, with the most specific nested path winning. Equal-specificity
  conflicts reject. Resolve definition defaults, instantiate path mapping, then
  resolve binding/theme and finally instance/local overrides; layout consumes
  resulting typed values. Readback includes value type, full binding/override and
  variable/theme identities, and document generation; stale generation, missing
  anchors, deleted references, type mismatch and ambiguous scope reject rather
  than return stale values. Deletion of referenced variables/themes or ranges
  requires repair in the same edit. No alias/expression graph in v1. Style,
  font and text changes invalidate affected text layout and ancestor frames.

Text anchors must use an explicitly reviewed stable text identity/range contract;
offset-only anchors are not stable under edits. How anchors are transformed by
existing RichTextDelta and what happens on deletion is an unresolved design item,
not a promise that the current RichText model provides them. Definition storage,
legal override targets, default identity allocation on future source edits,
layout numeric profile and resource limits likewise need concrete per-domain
decisions before a normative IDL can be produced.

## Operations, history, snapshot and reopen

Candidate `EditDesignState/1` carries a stable OperationId and document ID through
the existing Operation envelope, complete typed before/after entries (including
object/tree, mappings, definitions, variables, themes, bindings and overrides),
and an expected document generation or equivalent exact preimage guard. It may
include changes from all three domains in one operation, so creation/reparenting,
reference repair and style/layout changes need not rely on cross-operation
atomicity. Keyed collections have sorted unique stable IDs; ordered children keep
OrderKey semantics. Validate versions, types, limits, ownership, full resulting
graph, cycles, identity uniqueness and expectations before preparing one
OperationEngine ApplyPlan. Any failure leaves state, generation, ChangeSet,
history and emitted local operation unchanged. One successful operation increments
generation once, emits one canonical operation and one coherent ChangeSet. An
undo is an explicit guarded compensating operation restoring the full preimage;
it rejects on conflict, never clobbers intervening remote edits. Redo uses an
equivalent guarded forward edit. Existing OperationId retry/idempotency rules
remain in force. Derived layout does not itself create a commit. Exact guards,
history grouping and resource ceilings require review against existing owners.

The v4 snapshot contains the same full semantic state and identity graph at a
single committed fence, including explicit override presence, mappings, modes,
binding targets and all resources necessary for deterministic re-layout. On
open, preflight versions and capability requirements before constructing or
publishing a document; validate all references and digest and reject atomically
if incomplete, unsupported, invalid, stale or corrupted. Unknown kind, payload,
design version, action, value type, requirement, enum or field rejects; no partial
load or lossy re-save. A failed open preserves input bytes externally and can be
retried with an upgraded reader. Snapshot restore does not restore History under
the existing SDK contract. Axis supplies the checkpoint revision/frontier and
owns persistence; a commit is not a persistence acknowledgement.

## Compatibility matrix and loss

| Writer / reader | Expected behavior | Loss risk |
| --- | --- | --- |
| Existing v1–v3 / new | Preserve existing meanings and accepted bytes; Group/1 remains empty. Decode → encode equality where existing canonical rules promise it. | Zero intended; regression must prove it for retained corpus, not every possible external file. |
| New writer without design data / old | Continue emitting the pre-existing compatible version/profile; same as old-to-old. | Zero intended when its other existing feature requirements are supported. |
| New writer with design data / old Axiom | v4 and unknown fields/kinds/operation 21 reject before publication or mutation; may reject at preflight instead of version. | Zero on rejection if original bytes retained. Availability: 100% of such v4 files are unavailable to these readers. |
| New writer with design data / unrelated lenient reader | Protobuf parsing alone does not confer semantic support; it may ignore unknown data. | Up to 100% of the new design state can be discarded on rewrite, and references or visual meaning may be corrupted. Never offer such a rewrite as migration. |
| Unsupported version / new | Reject entire snapshot or operation; retain bytes for retry after upgrade. | Zero on rejection; feature remains unavailable until a compatible reader exists. |

No automatic upgrade of old Group/1 to Frame, no implicit detach, flatten or
downgrade. A future explicit export would be lossy and needs separately reviewed
scope and user choice. No probability or corpus coverage has been measured here.

## Materialization and verification plan

After concrete human approval and whichever source governance is required:

1. Version the accepted contract and, if required, publish an actual source
   authority then materialize its exact snapshot and manifest reference. Do not
   claim a Notion page, approval, fingerprint or freeze that does not exist.
2. Shared lane assigns reviewed proto fields, `object_kind_registry_v1.yaml`,
   `operation_registry_v1.yaml`, any new versioned machine projection, limits,
   Runtime semantic model, wire preflight, normalization, codecs, stateful
   validation, atomic OperationEngine path, snapshot/digest, capability handling,
   migration rules and History hooks. Other lanes consume that commit; W17 owns
   shared layout/text integration, W18 instance behavior, W19 resolution and
   invalidation. Integration proceeds serially after local review.
3. Resolve the locked Semantic SDK with `python tools/setup_build_environment.py
   --semantic --status` and use emitted `AXIOM_PROTOC`; do not rebuild protobuf.
   Refresh only the approved current descriptor and its hash; keep historical
   `descriptor.lock.pb` and historical FC08 artifacts unchanged. Run
   `verification/tools/validate_semantic_contract.py --root . --protoc <resolved>`
   and `python -m unittest verification.tests.test_current_semantic_descriptor`,
   extending their explicit allowed diff. Regenerate and check protocol copies,
   descriptor, schema and types via `python tools/release/protocol_package.py
   generate` then `check`; generated output is not authority. Update native C++
   and JS/WASM bindings from matching sources and package checks.
4. Independent reviewed golden fixtures: old v1–v3 corpus and Group/1 byte
   stability; v4 round trips and mixed features; absent vs explicit zero, false,
   empty and clear; invalid IDs, duplicates, limits, unknown fields/versions and
   incompatible readers; malformed and torn snapshots; tampered digests; stale
   generation and foreign refs; no partial mutation/output on every failure.
   Verify retry/idempotency, undo/redo exact identity restoration and conflict,
   local/remote paths, snapshot fence and canonical operations versus restored
   state. Differential native and matching JS/WASM canonical bytes and geometry
   include nested sizing/wrap, font fallback, modes, nested instances and style
   invalidation. Exercise public consumers and Windows ABI/package separately;
   Web alone is not cross-platform evidence. Existing evidence is not a new pass.

## Decisions needed to unblock

1. Approve the **repository-scoped** candidate approach and select the actual
   governance route: (A) explicitly accept a detailed scoped execution contract
   as in Table, if the owner confirms it can coexist with the frozen Notion scope;
   or (B) require architecture owner to publish the precise superseding Notion
   authority, then mirror it. In either case, approval here is not a claim that
   the external source was changed.
2. Approve or revise the candidate single v4 design bundle, tentative IDs/tags,
   reject-only downgrade, one atomic cross-domain operation, referential deletion
   policy, precedence and the v1 type/scope limitations above. Confirm layout
   numerical/font/line-breaking profile and stable RichText anchors, with the
   concrete limits and override targets supplied by the domain owners; without
   these, accepting an incomplete sketch cannot authorize shared implementation.

Until those decisions and an approved complete IDL arrive, do not change frozen
authority, manifest, proto, derived artifacts, codecs or feature implementation.
