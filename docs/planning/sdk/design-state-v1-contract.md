# W17–W19 design state: scoped execution contract

Status: **user-authorized repository-scoped execution contract; implementation
in progress, not admitted**. The user selected this scope on the Table precedent
(decision e2006), with ordinary implementation details assigned to the team.
This is not a Notion publication or a claim that the Notion freeze was changed.
The review baseline is `a127f7c4fc8d599359de903e393e34b6793e5220`; see
`docs/planning/w17-w19-shared-semantic-candidate.md` for authority provenance,
collision audit, compatibility matrix and verification plan. This more specific
contract records the team decisions where they refine the original candidate.

This contract does not claim that semantic owners, consumers, resource checks,
hard limits or atomicity have been implemented or verified. The three domain
owners reviewed the structural contract; the remaining implementation gates
below still apply. Historic semantic snapshots and Group/1 remain unchanged.

## Identity and encoding

New design identity IDs are present, nonzero 16-byte Id128 values in the
document-scoped design collision domain. They are Runtime allocated and never
recycled for another identity, including after
delete. Enforcing that rule requires persistent identity lineage and retirement
guards: checking only active records or relying on random allocation is not
proof of non-reuse. A linked materialized identity and its detached live object
are one identity with a guarded role transition, not two allocations. On
migration from v1–v3, historical retired identities cannot be recovered from a
snapshot alone; establish guards from migration forward and reject a historical
reactivation whose identity cannot be proved. The Operation envelope supplies
DocumentId and the full current basis; an Id128 alone cannot prove provenance.
The in-progress DesignStateV1 carrier has document and scoped identity records,
but their presence or successful decoding does not establish admission. The
lineage model retains active and retired records, with immutable
creation Operation or guarded adoption basis, original identity role and owner,
current role and owner, and the retirement Operation when retired. A linked
mapping's original owner and complete source path remain in its origin after
detach. Role or owner/path migration requires an explicit exact before/after
witness and final graph validation; a witness alone does not authorize it.
Scoped identities copied during detach additionally need their source scoped key,
full occurrence path and a verifiable copy preimage in their lineage. The
copy-source fields are claims: the owner must verify their preimage and graph
against trusted state, and cannot admit a copy or prove a historical inverse
solely because a digest and path were supplied.
For a copy, `source_preimage_digest` is SHA-256 over: a four-byte little-endian
length and UTF-8 `axiom.design.identity.copy.v1`; DocumentId's 16 bytes; an
eight-byte little-endian length and canonical `DesignIdentityKeyV1` bytes;
the outer instance's 16 bytes; an eight-byte length and canonical `SourcePath`
bytes; one byte identifying the source image; then an eight-byte length and
the canonical source image. Image kind 1 is the complete source ObjectRecord
for a scoped row, column or paragraph key; kind 2 is the complete pre-edit
DesignStateV1 for a document-scoped binding, range or endpoint. All lengths
are unsigned little-endian. The image must come from the guarded prestate,
the key and full occurrence path must resolve there, and the resulting digest
must match. This digest is not a capability, a History record, or proof that
the sender may perform the edit. Digest generation and verification are not yet
wired into admission.
Reactivation also requires the retained accepted retirement Operation and an
exact preimage check. Without it, including after a snapshot that did not retain
History, reject. The candidate budgets are 65535 document-domain entries and
65535 scoped entries, each also subject to the encoded Operation and Snapshot
budgets; exceeding a limit rejects instead of pruning history.
The caps do not make a valid v1–v3 document unreadable. If adopting its active
identities for the first design transaction would require 65536 or more entries
in either category, reject that transaction intact; do not discard objects,
rewrite the old snapshot, or claim historical deleted IDs were recovered.

DocumentId, OperationId and ResourceId keep their existing distinct domains.
Table rows and columns use separate keys scoped by table identity and axis kind;
the same bytes may occur in different tables or in the two axes. Paragraph
references include their owning object and complete text-container locator.
The released RichText text describes paragraph identity as document-unique, but
does not explicitly resolve the outer-document versus nested text-container
scope; this contract does not assert a wider uniqueness rule for legacy cells
or labels. Existing erase-mask rules remain in their original scopes.
Collections described as sets reject duplicate keys and are canonically sorted
by unsigned bytes of their complete key. Ordered object trees use existing
Placement/OrderKey. Required scalars and enums have explicit presence; zero
enum/version, missing required fields, unknown fields or values reject. Field
presence depends on the chosen action, target or sizing mode. Existing leaf
types retain their own rules, including strikethrough present only when true.
Oneof presence is required. Limits apply before allocation with checked arithmetic.

The following IDL records the assigned schema, not evidence of admission. Files are
split to avoid the circular dependency that a single `design_state.proto` would
create with `object.proto`. The in-progress generated files and registry must be
cross-checked with this contract and the integration head before admission.

`design_value.proto`, importing common, property and rich_text but not object:

```proto
edition = "2024";
package auditoryworks.axiom.v1;
import "auditoryworks/axiom/v1/common.proto";
import "auditoryworks/axiom/v1/property.proto";
import "auditoryworks/axiom/v1/rich_text.proto";
import "auditoryworks/axiom/v1/paint.proto";

enum DesignAxis { DESIGN_AXIS_INVALID = 0; DESIGN_HORIZONTAL = 1; DESIGN_VERTICAL = 2; }
enum DesignAlign { DESIGN_ALIGN_INVALID = 0; DESIGN_START = 1; DESIGN_CENTER = 2; DESIGN_END = 3; }
enum DesignSizing { DESIGN_SIZING_INVALID = 0; DESIGN_FIXED = 1; DESIGN_HUG = 2; DESIGN_FILL = 3; }
message DesignDimension { DesignSizing sizing = 1; double fixed_value = 2; }
message FrameChildConstraint { Id128 object_id = 1; DesignDimension width = 2; DesignDimension height = 3; }
message FrameContentV1 {
  uint32 version = 1; DesignAxis axis = 2;
  DesignDimension width = 3; DesignDimension height = 4;
  double padding_left = 5; double padding_top = 6;
  double padding_right = 7; double padding_bottom = 8;
  double gap = 9; DesignAlign main_align = 10; DesignAlign cross_align = 11;
  repeated FrameChildConstraint children = 12;
}
message SourcePathElement { Id128 definition_id = 1; Id128 source_object_id = 2; }
message SourcePath { repeated SourcePathElement elements = 1; }
message InstanceMapping { SourcePath source = 1; Id128 materialized_id = 2; }
enum InstanceOverrideAction { INSTANCE_OVERRIDE_INVALID = 0; INSTANCE_SET_VALUE = 1; INSTANCE_MASK_CHILD = 2; }
message InstanceOverride {
  Id128 override_id = 1; DesignTarget target = 2;
  InstanceOverrideAction action = 3;
  oneof value { PropertyValue property_value = 5; DesignValue design_value = 6; }
  SourcePath masked_child = 7;
}
message ComponentInstanceContentV1 {
  uint32 version = 1; Id128 definition_id = 2;
  repeated InstanceMapping mappings = 3; repeated InstanceOverride overrides = 4;
}
enum VariableType { VARIABLE_INVALID = 0; VARIABLE_COLOR = 1; VARIABLE_SPACING = 2; VARIABLE_TEXT_STYLE = 3; }
message DesignValue {
  oneof value { ColorValue color = 1; double spacing = 2; TextStyle text_style = 3; }
}
enum EndpointAffinity { ENDPOINT_INVALID = 0; ENDPOINT_BEFORE = 1; ENDPOINT_AFTER = 2; }
message TextEndpoint { Id128 endpoint_id = 1; Id128 paragraph_id = 2; uint32 scalar_offset = 3; EndpointAffinity affinity = 4; }
message TextRange { Id128 range_id = 1; TextEndpoint start = 2; TextEndpoint end = 3; }
enum DesignTargetKind {
  DESIGN_TARGET_INVALID = 0; DESIGN_TARGET_PROPERTY = 1; DESIGN_TARGET_FRAME_GAP = 2;
  DESIGN_TARGET_TEXT_STYLE = 3; DESIGN_TARGET_FRAME_PADDING_LEFT = 4;
  DESIGN_TARGET_FRAME_PADDING_TOP = 5; DESIGN_TARGET_FRAME_PADDING_RIGHT = 6;
  DESIGN_TARGET_FRAME_PADDING_BOTTOM = 7; DESIGN_TARGET_FILL_COLOR = 8;
  DESIGN_TARGET_STROKE_COLOR = 9;
}
enum TextContainerKind { TEXT_CONTAINER_INVALID = 0; TEXT_OBJECT = 1; SHAPE_LABEL = 2; TABLE_CELL = 3; }
message TextContainer { TextContainerKind kind = 1; Id128 row_id = 2; Id128 column_id = 3; }
message DesignTarget {
  Id128 object_id = 1; SourcePath instance_source = 2;
  DesignTargetKind kind = 3; uint32 property_field_id = 4; Id128 text_range_id = 5;
  TextContainer text_container = 6;
}
```

`object.proto` adds `FrameContentV1 frame = 15` and
`ComponentInstanceContentV1 component_instance = 16` to ObjectContent; allocate
ObjectKind 12/1 and 13/1 respectively. Neither uses or changes Group/1.

`design_state.proto` imports common, design_value, object and rich_text:

```proto
edition = "2024";
package auditoryworks.axiom.v1;
import "auditoryworks/axiom/v1/common.proto";
import "auditoryworks/axiom/v1/design_value.proto";
import "auditoryworks/axiom/v1/object.proto";
import "auditoryworks/axiom/v1/rich_text.proto";
message ComponentDefinitionV1 {
  Id128 definition_id = 1; uint64 revision = 2; Id128 root_source_id = 3;
  repeated ObjectRecord source_objects = 4;
}
message VariableV1 { Id128 variable_id = 1; VariableType type = 2; DesignValue default_value = 3; }
message ModeValueV1 { Id128 variable_id = 1; DesignValue value = 2; }
message ThemeModeV1 { Id128 mode_id = 1; repeated ModeValueV1 values = 2; }
message BindingV1 { Id128 binding_id = 1; DesignTarget target = 2; Id128 variable_id = 3; }
message LocalOverrideV1 { Id128 override_id = 1; DesignTarget target = 2; DesignValue value = 3; }
enum DesignIdentityScope {
  DESIGN_IDENTITY_SCOPE_INVALID = 0; DESIGN_IDENTITY_DOCUMENT = 1; DESIGN_IDENTITY_TABLE_ROW = 2;
  DESIGN_IDENTITY_TABLE_COLUMN = 3; DESIGN_IDENTITY_PARAGRAPH = 4;
}
enum DesignIdentityRole {
  DESIGN_IDENTITY_ROLE_INVALID = 0; DESIGN_IDENTITY_OBJECT = 1; DESIGN_IDENTITY_DEFINITION = 2;
  DESIGN_IDENTITY_SOURCE_OBJECT = 3; DESIGN_IDENTITY_INSTANCE = 4; DESIGN_IDENTITY_MATERIALIZED = 5;
  DESIGN_IDENTITY_VARIABLE = 6; DESIGN_IDENTITY_MODE = 7; DESIGN_IDENTITY_BINDING = 8;
  DESIGN_IDENTITY_LOCAL_OVERRIDE = 9; DESIGN_IDENTITY_INSTANCE_OVERRIDE = 10;
  DESIGN_IDENTITY_RANGE = 11; DESIGN_IDENTITY_ENDPOINT = 12; DESIGN_IDENTITY_ROW_ROLE = 13;
  DESIGN_IDENTITY_COLUMN_ROLE = 14; DESIGN_IDENTITY_PARAGRAPH_ROLE = 15;
}
enum DesignIdentityOriginKind { DESIGN_IDENTITY_ORIGIN_INVALID = 0; DESIGN_IDENTITY_CREATED = 1; DESIGN_IDENTITY_ADOPTED = 2; }
message DesignIdentityKeyV1 { DesignIdentityScope scope = 1; Id128 id = 2; Id128 owner = 3; TextContainer text_container = 4; }
message DesignIdentityCopySourceV1 { DesignIdentityKeyV1 source = 1; Id128 outer_instance = 2; SourcePath source_path = 3; bytes source_preimage_digest = 4; }
message DesignIdentityOriginV1 {
  DesignIdentityOriginKind kind = 1; Id128 creation_operation = 2; bytes adoption_basis = 3;
  DesignIdentityRole initial_role = 4; Id128 initial_owner = 5; SourcePath initial_path = 6;
  DesignIdentityCopySourceV1 copy_source = 7;
}
message DesignIdentityRecordV1 {
  DesignIdentityKeyV1 key = 1; DesignIdentityOriginV1 origin = 2; DesignIdentityRole role = 3;
  Id128 current_owner = 4; SourcePath current_path = 5; Id128 retired_by = 6;
}
message DesignStateV1 {
  uint32 version = 1; repeated ComponentDefinitionV1 definitions = 2;
  repeated VariableV1 variables = 3; repeated ThemeModeV1 modes = 4;
  Id128 active_mode_id = 5; repeated BindingV1 bindings = 6;
  repeated LocalOverrideV1 local_overrides = 7; repeated TextRange ranges = 8;
  repeated DesignIdentityRecordV1 document_identities = 9;
  repeated DesignIdentityRecordV1 scoped_identities = 10;
}
message ObjectTransitionV1 { Id128 object_id = 1; ObjectRecord before = 2; ObjectRecord after = 3; }
message DesignTextOwnerV1 { Id128 object_id = 1; Id128 definition_id = 2; TextContainer container = 3; }
enum DesignTextRepairAction {
  DESIGN_TEXT_REPAIR_INVALID = 0; DESIGN_TEXT_REPAIR_AFFECTED = 1; DESIGN_TEXT_CLEAR_AFFECTED = 2;
}
message DesignTextRepairV1 {
  uint32 step_index = 1; Id128 range_id = 2; DesignTextRepairAction action = 3;
  TextRange before = 4; TextRange after = 5;
}
message DesignTextTransitionV1 {
  DesignTextOwnerV1 owner = 1; RichTextDelta delta = 2; repeated DesignTextRepairV1 repairs = 3;
}
message EditDesignStateOpV1 {
  DesignStateV1 before = 1; DesignStateV1 after = 2;
  repeated ObjectTransitionV1 objects = 3;
  repeated DesignTextTransitionV1 text_transitions = 4;
  Id128 inverse_of_operation_id = 5;
}
```

`snapshot.proto` adds `DesignStateV1 design_state = 12`, and `operation.proto`
adds `EditDesignStateOpV1 edit_design_state = 21`. Operation envelope remains
schema 1, payload version 1. The root is explicitly present for a v4 document,
including an empty root if a design document has been emptied; v4 requires
`design-state-v1` and reader bit 16384. v1–v3 documents have no design state;
do not silently promote them without a design edit. Existing content stays in
its version and no Group conversion occurs.

## Semantic rules

### Frame

Frame's own axes are FIXED or HUG; fixed value is present only for FIXED and is
finite in [0, 1000000], including zero. Padding and gap share that range. Child
axes are FIXED, HUG or FILL, and fixed value is present only for FIXED. Each
child constraint specifies at least one axis; either axis may be absent and then
uses the child's intrinsic authored size. Explicit HUG asks for intrinsic
measurement. Each constraint names one direct child and may occur once;
Placement and OrderKey own membership and order. All direct children are managed.
Parent-assigned FIXED or FILL controls that axis of a nested frame for the
derived solve without changing its canonical sizing; a parent-resolved FILL
extent permits nested same-axis FILL. A HUG axis depending on same-axis FILL is
invalid. To keep coordinate semantics explicit v1 rejects managed children with
nonidentity linear transform; translation is derived rather than authored to the
document. A child fixed on both axes needs no intrinsic measurement; otherwise it
must support the required per-axis intrinsic or constrained measurement. Text
requires width-constrained measurement. Zero-width text is unavailable in the
current service and fails the derived solve, as does an unavailable resource;
neither failure rejects an otherwise valid semantic commit or returns partial layout.

Use the W17 flow: measure non-fill, divide nonnegative remaining main
space evenly among fill children, give cross-axis fill the available inner size,
allow overflow, align even negative remainder, and do not implicitly clip. Empty
hug is padding. The fully expanded tree includes its root, frames, leaves and
instances; it is limited to 4096 nodes and root depth zero through depth 32.
Each input and checked finite intermediate/output is bounded in magnitude by
1000000; overflow fails the derived solve. Text measurement uses
the same font bytes, shaping and line-breaking version and resource readiness on
all compared clients. Solver arithmetic uses finite IEEE binary64, round-to-nearest
ties-to-even with no contraction/FMA. Text uses the existing float and
SkParagraph/ICU implementation: 1/1024 document unit is a comparison test target,
not a guarantee. Detect and fail natural measurement that would be clipped at
the current 4096 probe width until an unbounded measurement is supported. No
cross-platform equivalence claim is made until actual engine version, build flags,
font/fallback material, wrap thresholds, resource failure and tolerance are
verified. All recomputation is derived and
never writes a hidden transform or size Operation.

#### Presentation of an unstyled empty Frame

For this repository-scoped execution contract, an unstyled Frame with no
children draws no fill, border, placeholder pixels or other ink of its own.
The editor may display a selection outline as an interaction hint; that hint
is not exported. This rule does not give Frame the Group/1 type or change the
existing Group path, an authored transform, or the rule against implicit
child clipping.

When both derived layout dimensions are positive, point and area selection
use the layout rectangle under its final world transform. Existing boundary,
intersection or containment mode, hierarchy, visibility and locking rules
still apply; a world axis-aligned bounding box is only a broad-phase filter,
not proof of a hit. If either derived dimension is zero, preserve the actual
dimensions and identity but return no point or area hit for the Frame itself;
do not expand it into a line or a minimum hit region. A hidden Frame does not
draw or hit. These rules apply to the Frame itself, not to a derived or
authored change to its children.

The Frame itself contributes neither export ink nor drawable-content bounds.
Explicit canvas or export regions retain the existing size and background
behavior. Empty-content or zero-area export follows the existing empty-document
rules. These requirements do not change frozen external contracts, public
protocols or historical snapshots, and do not by themselves admit a semantic
write or authorize publication.

| Case | Required result |
| --- | --- |
| Visible, positive width and height | No own ink; select against the transformed layout rectangle, including a rotation or shear, after broad-phase filtering. |
| Point or query inside the broad-phase AABB but outside the transformed rectangle | No hit from that Frame; the AABB alone cannot grant one. |
| Fixed zero width or height | Preserve zero size and identity; no own point or area hit and no artificial hit expansion. |
| Empty HUG | Resolve each HUG axis to the sum of its two paddings; apply the positive- or zero-dimension rule to the result. |
| Hidden or locked | Hidden never draws or hits; locking follows the existing selection rules without changing geometry. |
| Selected Frame and export | The editor hint may be visible, but no hint, placeholder or Frame ink enters export or expands drawable-content bounds. |
| Empty content or zero export area | Follow existing empty-document behavior; preserve an explicitly requested region and its existing background rules. |
| Frame inside a hierarchy | Keep authored transforms and hierarchy ordering; use existing intersection and containment modes, and do not convert to Group or implicitly clip children. |
| Ordinary Group/1 | Preserve its existing rendering, selection and export behavior. |

W7 commit `03443fd8374dbd7d13f8338ef21f34727f5a3611` is an older
source-profile planner for existing Section children, with independent
operations; it is not a persisted Frame or an authority for Frame appearance,
atomic admission or publication.

### Components

Source records are a document-scoped definition tree, not extra live scene
objects. Definitions have exactly one root and unique source IDs, valid supported
object records and acyclic placement tree; definition reference graph is acyclic.
The first path element names the outer instance's definition. Each nonfinal
element names a concrete source ComponentInstance in that definition; the next
definition ID must match that instance's referenced definition. The last element
names the target source object. Reject empty, skipped, wrong-definition and
non-instance intermediate paths. Repeated nested definitions are distinguished
by their source instance prefixes. Every valid path, masked or not, has one
mapping; keys and materialized IDs are unique and disjoint from source,
definition, other instance and unrelated live identities. Bare ID is not proof
of document provenance: commands validate the document and full basis. At most
4096 source records per definition, 32 nested
definition edges, 65535 total live mappings, 65535 total instance overrides and
4096 affected instances per edit. Reordering does not alter source path identity;
adding allocates fresh mappings, deletion restores exact previous IDs on undo.
An authored definition target names its globally unique source ObjectId with no
occurrence path. A target authored on a nested source instance names that source
instance and a path relative to its definition. An instance-specific target
names the live outer instance and full occurrence path; a source ID alone must
not select one of several occurrences. All lookup results remain scoped to the
same owner-validated document and generation.

The v1 override targets an entire applicable registered PropertyValue or an
explicit typed design target below; arbitrary partial style members, generic
null, transform, size and structure are unsupported. `SET_VALUE` requires a
target and the matching property or design value, including explicit
NoFill/NoStroke and values equal to the source; masked_child is absent.
`MASK_CHILD` requires a non-root source child subtree path and forbids target and
value. Override ID is unique; the conflict key includes target, action and field
when relevant, so a mask and same-path property override can coexist. A mask
suppresses the subtree's presentation while retaining mappings, descendant
bindings and overrides; clearing it restores them. Clearing removes exactly the
override record; it is not a null write.
Sort paths lexicographically by each unsigned 16-byte definition ID then source
object ID, with a shorter equal-prefix path first. A v1 detach with retained
masks rejects; masks may be cleared and detach performed in the same atomic
operation if its inverse restores them. This includes masks in nested links
within the detached region; v1 does not silently drop or preserve an unverified
nested mask. Whole-property and overlapping color
overrides at equal depth conflict; a deeper color override changes only color.
NoFill and NoStroke cannot be color targets.
IDs, complete nested paths, revisions, masks and presence persist. Remove source
or definition only if the same edit removes or repairs all dependent mappings,
overrides and bindings. Missing, wrong-kind, foreign or cyclic references reject.
Detach creates independent descendants in the same edit, preserving materialized
IDs, authored override values and any bindings that can be relocated without
ambiguity, not evaluated theme values or derived layout; otherwise reject.
The live instance root keeps its ObjectId when it becomes an independent live
object, usually a Group/1 whose content stays empty. Its instance-to-object role
transition requires an explicit witness and verified preimage and postgraph;
the reverse requires trusted accepted detach history, not a self-declared
object-to-instance transition.
Nested linked instances remain linked unless explicitly detached by the same
edit; relocate their mappings, paths and overrides without duplicate ownership,
or reject. When an outer instance becomes a live nested ComponentInstance,
its deeper mapped IDs remain linked and are re-owned by that instance with an
exact witnessed path-prefix change; they do not simultaneously become live
objects. Untouched sibling occurrences and their source definitions stay intact.

Only a path that actually becomes an independent live Table or text object
creates new scoped row, column or paragraph keys under that live owner. Source
keys remain active. The new keys may reuse source Id128 bytes because the
container/axis scopes differ, but must carry a verifiable source key, full
occurrence path and guarded copy preimage. A previously retired destination key
is not new on redo: reactivate it only with the trusted original detach and
exact retirement guard. On snapshot-only reopen without required History, reject
that redo instead of reassigning the key.

Definition-owned binding, range and endpoint identities remain with their
definition for sibling instances. If a detached live object needs an inherited
binding, create new binding/range/endpoint identities with guarded source and
occurrence provenance; never move the definition identities away from siblings.
An instance-exclusive binding and its range/endpoints may retain their IDs only
when every reference to that target moves together to the new live container,
without conflicting precedence or dangling references. Otherwise split with
fresh identities or reject; do not infer identity from matching values. The
post-detach graph, provenance and budgets must validate in full. Undo restores
the entire original graph and exact identities under accepted-operation and
preimage guards; redo likewise verifies the accepted inverse and retirement
lineage. A snapshot does not itself restore History.

### Variables, ranges and resolution

Each variable has exactly one value of COLOR, SPACING or TEXT_STYLE and every
mode value has the same type. A mode without an entry inherits variable default.
Zero modes requires absent active mode; nonempty modes require exactly one valid
active mode. Color uses existing color validation; spacing uses [0, 1000000];
TextStyle uses existing validation and its referenced font must resolve in the
document manifest. At most 4096 variables, 256 modes and 65536 combined bindings
and local overrides per document, in addition to global encoded-byte limits.

Target object_id identifies an ordinary live object, a definition source record
or the instance root; instance_source is present only for the latter. PROPERTY
is for whole registered property overrides. FRAME_GAP and FRAME_PADDING_* accept
spacing on a Frame. FILL_COLOR and STROKE_COLOR address the color of an existing
solid or pattern fill or existing solid stroke, preserving all other fields and
rejecting NoFill or NoStroke. TEXT_STYLE requires a range, text-container locator
and complete TextStyle. The locator identifies standalone RichText, Shape label,
or a Table cell by stable row and column IDs; row/column are present only for a
cell. Unused fields are absent, and target kind, path, field and range designate one unambiguous
target. Range IDs and endpoint IDs are document-unique. Multiple records may
refer to one range ID only at the same object, path and text container. Distinct
range IDs may not overlap for the same text-style target at equal specificity.
Each range must be referenced by a binding or override. Each keyed collection is
also subject to the existing 65535-item generic limit. Per text transform, cap
ranges at 65535, paragraphs and initial runs at 65536 each, steps at 4096, cumulative
preimage and inserted UTF-8 at 8 MiB, estimated byte work at 64 MiB, and
estimated range/paragraph/run work at two million. Existing operation and
snapshot byte budgets also apply; overflow or a limit failure rejects the whole
command without partial output. The combined range-reference preflight for one
document also rejects more than 64 MiB of cumulatively scanned text bytes or
two million total range, paragraph and run visits across its resolved groups.
The existing two-million-unit Operation geometry budget counts all source
records in both design-state images and all object before/after images; repeated
preimages are counted each time they appear in the Operation.
Bindings and overrides each have unique IDs and unique target keys.
An override does not erase its binding. Resolve definition authored state and
bindings, then mapped nested occurrence, active mode or variable default, then
the most-specific explicit instance/local override by source path depth; local
and instance overrides at equal depth for the same target conflict and reject.
No variable aliases or expressions. Deleting a referenced
variable/mode/font/range without same-transaction repair rejects. Color, text,
font or spacing change invalidates render, text measurement and affected Frame
ancestors at the same semantic generation.

Text endpoints are independently allocated stable IDs, each with paragraph ID,
scalar offset and BEFORE/AFTER insertion affinity. They are not character IDs.
Apply each RichTextDelta step to both text and all affected endpoints atomically:
insertion shifts offsets after the insertion, and offsets at insertion shift iff
AFTER; deletion shifts offsets after its interval left by its length, maps the
interval boundaries to its start, and rejects endpoints strictly inside the
deleted interval. Any deletion intersecting the half-open bound range rejects
unless the same transaction clears or retargets it. Split moves offsets greater than the split to the new
paragraph, subtracting the split offset; at the split BEFORE remains in the old
paragraph and AFTER moves to offset zero in the new paragraph. Merge moves all
second-paragraph endpoints to the first plus the original first length. Reject
reversed or empty ranges, invalid scalar boundaries, uint32 arithmetic overflow or
ambiguous restore-state mapping; a single design transaction may instead update
text and repair or clear affected bindings. Style-only steps leave endpoints
unchanged. The endpoint transformation and text change must share one apply
plan, one history entry and one ChangeSet. In v1, edit of text containing an
anchored target uses EditDesignState with exact before/after text object and
design state. Existing EditRichText and RestoreRichTextState operations targeting
that text reject before mutation; no implicitly changed design data is omitted
from operation bytes. Before/after images alone cannot identify an edit in
repeated text. The operation therefore also needs the exact ordered steps, a
document-bound canonical container identity and explicit scoped repair/clear
actions, with their before/after guards. Derive affected ranges and endpoint
changes step by step, reject extra, missing, duplicate or foreign repair entries,
and compare the resulting complete text and design state. A repair is not a
blanket exemption to retarget an unrelated range. For multiple table cells,
stage all distinct container edits against one object before comparing its full
postimage. Missing, ambiguous or stale state rejects.

Undo requires the exact validated original operation and retained guarded
History evidence, in addition to swapped images; an untrusted self-declared
restore or a list of range IDs does not prove historical provenance. After a
snapshot reopen, History is absent, so reject a claimed inverse if the necessary
original operation evidence is unavailable. A separately authorized intentional
retarget is a new edit, not evidence of historical undo. The current wire
carrier uses `EditDesignStateOpV1.text_transitions` at tag 4 and optional
`inverse_of_operation_id` at tag 5. Each transition names either a live object
or a definition and its source object, an exact text container, an ordered
RichTextDelta and explicit repairs. For a table the container includes the
row and column IDs, scoped to that table. The object/definition and container
identify the canonical text owner; instance-specific references additionally
retain the outer instance and full occurrence path in their existing targets.
Materialized IDs alone do not identify a separately editable text owner.

Distinct owner/container keys are canonical and unique; a writer sorts those
keys but never sorts delta steps. Each repair is keyed by zero-based step and
range ID and contains the complete range preimage. REPAIR_AFFECTED also has a
complete postimage with the same range ID, endpoint IDs and affinities;
CLEAR_AFFECTED has no postimage. Repairs must exactly cover ranges that the
step cannot automatically transform; spurious, duplicate, missing or foreign
repairs reject. A clear also needs all affected binding and override references
to be removed or repaired in the same transaction. V1 supports a repair entry
on a deletion or paragraph merge step: a range consisting of the paragraph
boundary can collapse on merge. Other intentional retargets need a separate authorized
edit. For multiple cells, apply unique transitions to one staged object before
comparing the complete object postimage. Source edits must account for every
affected occurrence path. Mixed source/instance structural migration and text
edits reject until their phase order and identity migration are verifiable.

The operation has at most 65535 text transitions and 65535 repair entries in
total, 4096 delta steps in total and 8 MiB of inserted UTF-8 bytes in total;
the 32 MiB operation limit and stricter transform work limits also apply.
The current private repair analyzer reuses a per-range transformer and charges
every rescan; even a document under the range-count cap can exceed the work
budget and reject. The ordinary no-repair preflight retains the bulk transformer.
These are conservative limits, never permission to omit ranges or truncate work.
The text digest alone does not cover geometry or properties: guard the complete
ObjectRecord and DesignState preimages separately. An inverse marker is a
reference to a trusted accepted original, never proof by itself. Compare the
retained original and exact guarded preimages; if the necessary original is not
available, including after a snapshot-only reopen, reject. Table and definition
sources require container-bound digest and ownership validation before use.
For the currently supported inverse candidate, `inverse_of_operation_id` names
the accepted original, the inverse carries no text transitions, and its full
state and object images are exactly swapped. The original retains the ordered
forward steps and repair decisions; an empty inverse transition list is not a
standalone edit witness. Ledger-bearing states remain unsupported by this
candidate until retirement/reactivation is validated rather than blindly
swapped. The single-container redo candidate requires both the accepted inverse
and its accepted original forward operation; a lone inverse after reopen is not
sufficient. Redo also requires identity lifecycle checks before admission.
This wire representation is repository-local and in progress. A codec round trip
does not authorize it; anchored edits and undo remain closed in OperationEngine
until the complete validator, history and snapshot paths exist.
Text with no anchored target retains the existing EditRichText path.

## Atomic commit and history

EditDesignState compares complete `before` design state with canonical current
state; absent before or after explicitly represents a document without design
state. The first design edit records the actual absent before image; its guarded
undo follows the first-edit exception below. It validates sorted
unique transitions against exact object preimages, then
validates complete post-state including object references, structural hierarchy,
resources and budgets. A transition needs before or after, both implies replace,
before only delete and after only insert; embedded IDs must match the key. An
equal before/after object is permitted only as the exact guard for a text
transition on that live object, since ordered edits can restore identical text
while changing an anchored range. At least one state or object value must
actually differ. Whole-state compare is
deliberately conservative; a remote intervening edit may cause rejection. The
existing OperationEngine stages object and design-state writes together and
publishes exactly once after complete validation. Rejections publish nothing,
advance no generation and create no History or outbound operation. Existing
operations that can invalidate these invariants must also validate the resulting
graph or atomically update it, including RichTextDelta anchor transforms; no
shortcut is allowed through an SDK-local state owner. This includes deletion,
reparent, text restore, resource removal, undo, remote apply and snapshot load.

Except for the first-edit identity exception below, undo is a new Operation with
before/after swapped and exact current guards, not a local rollback or a second
hidden state; anchored text additionally needs
the validated forward operation and guarded History described above. If a remote
edit conflicts it rejects atomically; redo likewise guards its own expected state. Snapshot v4
contains the exact design graph, objects, manifest and requirements at one
committed fence; the v4 digest specification must include the canonical new
field and preserve older digest definitions. Validate complete graph and digest
before publishing a reopened document. Snapshot restores no History. Operation
admission, commit, local durability and cloud acknowledgement stay distinct.

### First design edit and persistent identity exception

For a first successful design edit, the canonical before image is genuinely
absent, not a synthesized empty DesignStateV1. Reserve identities and prepare
the complete operation, history and scene without publishing any part. Only an
actually committed design edit establishes a present design root and the v4
requirement. A failed, stale, rejected or merely prepared edit, a design no-op,
and ordinary legacy edits do not establish a root or promote a document.

The guarded undo of that first committed edit is a new operation. It must use
the real accepted forward operation, current full preimages and a fresh actual
inverse OperationId, and restore the complete authored objects and user-visible
content of the original before image. Its design after image is nevertheless
present: it retains the minimum identity lineage and required metadata rather
than swapping back to an absent root. Retire only identities created by that
forward edit which become inactive, with `retired_by` equal to the inverse's
actual OperationId. Active identities of pre-existing objects and text
containers, including those established by a verified legacy adoption, remain
active with their verified origins and roles. A mapped instance identity is not
a live object merely because it has a mapping; masked source paths still have
their required mappings. No other new live definition, instance, binding,
range, override, mode, object or derived layout survives solely to keep the
root. Existing references and ranges still needed by the restored graph must
remain valid; an unprovable or conflicting restoration rejects intact.

This exception changes the design root's identity lineage only; it does not
weaken exact guards on object preimages, authorization, resource and history
evidence or the final graph. Later edits, sibling instances, overrides, detach,
resource changes or other intervening state that invalidate an expected full
preimage reject the inverse rather than expanding its deletion or silently
discarding newer work. The actual accepted inverse is retained in the owner's
History/operation evidence. Redo starts from the actual present root and
post-undo object images, proves both same-document accepted forward and inverse
operations, and reactivates the original identities only after verifying their
roles, full paths, origins and exact retirement guards. A snapshot does not
restore History: after reopen, unavailable accepted-operation evidence cannot
authorize undo, redo or identity reactivation. New edits must not recycle the
retained identities.

The resulting root, including an empty-content root and its active/retired
lineage, is saved and digested as v4 with `design-state-v1`; it is never silently
downgraded. A reader lacking the requirement rejects the document without
partial load or lossy re-save. A root with no active design semantics may use
the ordinary scene only after the same owner proves the complete current graph,
identity inventory, resource generation and absence of unknown or unsupported
design semantics; the root's mere presence or a caller-supplied flag is not that
proof. Rendering, hit testing and export must consume one validated generation.

This exception is limited to the new design operation and v4 design state. It
does not amend the released RestoreObjects eligibility, its source parity or
snapshot rules, existing ordinary undo, Group/1, or the frozen external semantic
authority. It does not itself open design admission or modify a published
protocol. Ordinary v1–v3 documents, failed first edits and ordinary-only edits
retain their existing roots, formats and behavior.

Minimum verification before admission, in addition to existing cross-domain
checks:

| Case | Required result |
| --- | --- |
| First successful Frame or definition/instance edit | Real absent before; one atomic commit and accepted record; present v4 root with complete live identity inventory. |
| Rejection, stale owner/resource, preallocation only or no-op | Original graph, absent root, generation, History and publication unchanged; no new persisted identity. |
| Retry and collision | Equivalent accepted OperationId is idempotent without a second History entry; different payload with the same ID is rejected. |
| First edit with no new identity | A genuine committed design change still establishes v4; rejected/no-op or ordinary edits do not. |
| First undo with pre-existing ordinary objects and text | Restore all original values; preserve verified adopted live object and scoped paragraph identities; retire only identities newly made inactive by the forward edit. |
| Last Frame and last instance | No active Frame/instance remains after guarded undo; every instance path, including masked paths, has its identity retired, without inventing a live materialized object. |
| Active mode, equal/zero override, final reference | Restore active-mode presence and exact explicit override presence/value; remove a final unreferenced range only when permitted, and retain every still-referenced range. |
| Undo after intervening edit or branch | Full-preimage conflict or missing evidence rejects without partial changes; a later branch cannot erase intervening work or reuse retired IDs. |
| Redo in the same session | Verify actual accepted original and inverse, actual post-undo state and retirement IDs; restore exact identities and values once, or reject atomically. |
| Save, reopen and old reader | v4 digest and lineage round-trip; unsupported readers reject; snapshot-only reopen cannot recreate History or reactivate IDs without retained accepted evidence. |
| Unused root and ordinary documents | Prove no active design semantics before ordinary scene/hit/export; Group/1, ordinary undo and RestoreObjects keep their released behavior. |
| Budgets and failures | Enforce complete graph, identity, resource, forward/inverse byte and work budgets before allocation or publication; failure yields no partial state, boxes, History or receipt. |

For algorithm 1, retain the released v3 semantic projection framing unchanged.
For schema 4, after that projection append a little-endian u32 length and UTF-8
bytes of `axiom.design-state.v1`, followed by a little-endian u32 length and the
canonical protobuf bytes of the required DesignStateV1, then SHA-256 the framed
bytes. The checkpoint digest continues to hash the complete canonical snapshot
with checkpoint_digest absent, including the calculated document digest and the
new field. Missing design state rejects; v1–v3 never append the extension. This
describes the hash only and is not permission to skip graph or capability checks.

## Review and implementation gates

W17, W18 and W19 reviewed the shared sizing, mapped occurrence, target and text
semantics; their independent helpers do not establish end-to-end behavior. The
entire text-range transform must be reconciled with the existing
`RestoreRichTextStateStep` and with same-operation cross-domain text repair;
the object transition is not yet proof that every text edit is safely
expressible. The scoped protobuf Operation codec performs structural wire
checks, but successful encoding or decoding does not establish graph validation
or commit. OperationEngine admission and Snapshot v4 migration remain closed
until their full checks are implemented. Domain owners must not create duplicate
canonical storage while waiting. No feature is complete until the verification
matrix in the candidate has been exercised on matching real consumers.
