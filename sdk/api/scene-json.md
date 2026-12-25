# Scene JSON v1 candidate

This candidate supports root shapes, a constrained plain-text form, simple
connectors, and compact round strokes. It is an interchange view over the
canonical document, not a replacement for `.axiom`, Axis, or the Operation
stream. `scene-json.schema.json` defines its structure; the SDK performs
additional checks for UTF-8 size, uint64 range, unique IDs, references, hint
bounds and routing. Structural schema validation alone is insufficient.

The Web SDK root exports `validateSceneJson(value)`, a synchronous, DOM-free
check that returns true or throws `AxiomError` with a validation code and
details. It does not mutate the value or establish that a particular Runtime
can import it: resource availability, supported translation, target basis,
commit and durability are checked separately by the existing import path.

IDs are nonzero 128-bit values encoded as 32 lowercase hex digits. Positions
are document-space units; `[a,b,c,d,tx,ty]` maps `(x,y)` to
`(a*x+c*y+tx,b*x+d*y+ty)`. Shape dimensions are local units, and colors are
RGBA channels in 0–1. Draft files preserve and compare all supplied shape style values,
including disabled colors and widths.
For a shape with `strokeEnabled: false`, canonical Runtime state stores no
stroke color or width. Runtime export supplies valid default values for those
fields; it cannot round-trip the disabled input color or width. Comparison of
Scene objects ignores those fields while the stroke is disabled, so changing
only those fields is already applied. To restore a specific stroke, set
`strokeEnabled: true` and supply the desired color and width explicitly.
The same rule applies to fill color while `fillEnabled` is false.
Connector endpoints refer to shape IDs or contain free
points; hints are normalized target coordinates and cannot equal the center.
Connector stroke `null` means no explicit canonical stroke property, not a
request to erase a stroke. Marker values retain the Runtime marker enum. Round
strokes contain canonical compact knots and uint16 effective pressure, not input
samples; seeds are decimal uint64 strings. Only the documented default round
brush configuration subset is accepted. Erase masks and additional properties
cause rejection.

Text uses the SDK plain-text creation style: 16-unit black text, one default
font and left-aligned paragraphs. `fontId` is a resource identity, not font
bytes; import checks that it matches the target's available default font.
The illustrative example uses the bundled Noto Sans Latin resource ID and
requires that same font to be the target default. Paragraph/run identities are newly created
on import; structured text, different formatting and missing fonts are rejected.
Axis and the host retain responsibility for resource bytes and durability.

Export enumerates canonical roots, including hidden roots, and fences each read
against one Runtime generation. It rejects nested documents, more than 4096
roots, images, other brush families, erased strokes, groups, sections, tables,
vector paths, rich text outside the supported form, and unsupported object
properties instead of omitting them. Import validates the full scene before any
mutation and accepts only translations for shapes and text; connector targets
must already exist or appear earlier in the input. New objects are appended in
input order; pre-existing objects and their stacking order are preserved. The
same ID and equivalent content is `alreadyApplied`, while a differing object is
a conflict. The caller must supply a basis obtained from the target Runtime;
it carries an SDK-owner token, document ID, complete view and attachment identity, and the
Runtime-local generation. A foreign or stale basis is rejected. Read a fresh
basis after reopening a Runtime rather than reusing one from the old session.

`applyScenePatch` accepts explicit before/after values. It supports add and
remove, one-object translation, plain text replacement, simple shape style,
and one connector endpoint change per item; other changes reject. A before
value mismatch is a conflict, preventing overwriting a user's edit. An absent
remove reports `alreadyAbsent`. Both APIs preflight the batch, then issue
independent Runtime Operations with a generation check for each item; they do
not promise batch atomicity. Results contain the successful prefix, the failed
item and the next item index. The returned basis reflects only the last known
successful item. An `unknown` failed outcome requires inspecting
the target at a fresh generation before retrying; reported commits establish
Runtime application, not presentation or Axis durability.

`readBuildInfo().features.sceneIncrementalCancellation === 1` advertises that
the incremental APIs optionally accept an `AbortSignal` in their options.
Cancellation is cooperative between items: a pending item is allowed to
finish, and no subsequent item is dispatched after cancellation is observed.
The result reports the known committed prefix and the first cancelled item as
`failed` with code `CANCELLED` and outcome `rejected`; `remainingFrom` still
points after that item. If the pending item's result is unknown, that unknown
outcome takes precedence over cancellation. Re-read and reconcile the failed
item before any deliberate retry. Cancellation does not undo committed items,
and a caller waiting on an unresponsive in-flight operation may still wait for
that operation to settle. A signal that stops providing a boolean `aborted`
value reports `INVALID_SIGNAL` at the next item, preserving the known prefix.
Atomic APIs do not accept this option.

`readBuildInfo().features.scenePatchAtomic === 1` advertises the separate
`importSceneJsonAtomic(scene, {basis})` and `applyScenePatchAtomic(changes,
{basis})` methods. This first version accepts only additions of root shapes
with translation transforms, at most 4096 input objects. Other object kinds,
updates, removals and unsupported transforms reject with `UNSUPPORTED_ATOMIC`;
there is no fallback to the incremental APIs. Existing equivalent shapes are
reported as `alreadyApplied`, and conflicting IDs reject. An empty or entirely
equivalent batch returns `noChange` after checking the full basis. New shapes
are appended in input order in one canonical InsertObjects Operation, with one
History action; the returned commit contains the actual operation ID and stamp.
Resource, operation-size, ordering-key and DataPort limits may reject a batch
below 4096. Inputs are copied at invocation. A rejected native command has not
committed; a lost response or transport failure after dispatch has unknown
outcome, and requires a fresh read before any deliberate retry. Runtime commit
does not imply presentation, local durability or cloud acknowledgement.

### Grouped programmatic edits

`readBuildInfo().features.programmaticIntentGroup === 1` advertises the
Runtime-owned grouped edit path. `beginIntentGroup({groupId,basis})`
starts an empty group. The caller supplies a fresh nonzero 128-bit `groupId`
and distinct nonzero 128-bit `batchId` values for its requests; a group ID
is scoped to the current Runtime lifetime. The host must isolate these IDs
between its authorized clients: an ID is not an access grant. Every request
also carries a fresh, complete SDK `basis` for the current document and target.

`previewIntentGroupTransform({groupId,batchId,basis,objectIds,matrix})`
prepares the same bounded transform as a commit and returns parent-local
object matrices as value data. It does not present pixels, write a canonical
Operation or add a History item. Its basis can become stale immediately;
the caller must read a fresh basis before a later commit. Preparing, rejecting
or cancelling a preview never commits it.

`transformIntentGroup` accepts the same request and applies its supported
object transform as one atomic Runtime Operation. `insertIntentGroupShapes`
accepts one nonempty array of at most 4096 root shapes with translation-only
transforms, assigning one canonical InsertObjects Operation to the batch.
Existing or repeated object IDs reject the batch; there is no implicit replay.
Successful calls with the
same group are one local History action. These calls commit incrementally:
the entire group is not an atomic transaction and earlier successful batches
remain committed if a later batch rejects. A no-change transform records the
batch ID with an empty `commits` array and creates no Operation or History
action. An intervening edit to a group target, or one that cannot be
safely reordered, causes an append or subsequent Undo to reject rather than
remove that edit. Independent edits retain their own History action. Undo and
Redo use the normal local History ordering and emit compensating Operations.

`readIntentGroup({groupId,basis})` returns the committed batch IDs and each
Operation ID, Runtime epoch, ordinal and semantic generation. A repeated
committed `batchId` is rejected before a new write. After a lost response,
obtain a fresh basis and inspect this receipt before deciding what to do; do
not automatically resend. `finishIntentGroup` closes the group while retaining
its committed receipt; it does not undo already committed batches. A lost
finish response can be resolved by reading `closed`. `historyApplied` is false
if the entry is undone, discarded, or the group has no committed batch; it is
not a durability indicator. Runtime destruction, process failure or restore
discards this in-memory receipt; absence after that point does not establish
whether an earlier write committed. Consult the authorized document and its
durable Operation history instead. At most 128 group IDs and 4096 committed
Operations per group are retained per Runtime lifetime; no silent eviction or
cross-Runtime token reuse occurs.

This initial grouped path supports programmatic transforms and root shape
insertions only. It does not silently fall back to independent `ScenePatch`
operations, supply an isolated renderer, or extend the default MCP. The host rechecks read/write permission
for every request and owns cancellation, presentation and persistence policy.
