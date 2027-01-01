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
RGBA channels in 0–1. Connector endpoints refer to shape IDs or contain free
points; hints are normalized target coordinates and cannot equal the center.
Connector stroke `null` means no explicit canonical stroke property, not a
request to erase a stroke. Marker values retain the Runtime marker enum. Round
strokes contain canonical compact knots and uint16 effective pressure, not input
samples; seeds are decimal uint64 strings. Only the documented default round
brush configuration subset is accepted. Erase masks and additional properties
cause rejection.

For shapes, `strokeEnabled:false` hides the stroke and retains its RGBA color
and width. Likewise, `fillEnabled:false` retains the solid fill color. Disabled
paint stays editable by ID and participates in import, retry and `before`
comparisons at the same float32 precision as enabled paint. A change only to
hidden paint commits an edit. A retry with identical values is a no-op, while
a different value at an existing ID conflicts on import. To re-enable, change
only the flag in the latest exported object. A patch only sends changed style
fields to the Runtime.

The Scene JSON v1 fields and the Axis storage path are unchanged. A shape with
non-default retained paint uses the retained shape paint extension in Operations
and requires `retained-shape-paint-v1` in Snapshot v3. Check reader compatibility
before sharing these edits with older clients. Empty legacy paint reads back the
SDK defaults. Values discarded by an older writer can only be recovered from
another copy that still contains them.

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
