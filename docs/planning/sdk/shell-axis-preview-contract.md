# Product Shell and Axis consumer bridge preview

Execution base: `4fc3ebfe1325c9197024f1cd7137e54473a1c76d`. The user's explicit
request authorizes opening these existing owners to external consumers. ADR-0025
owns the separation of Shell, canonical Operation and external Data responsibilities.
ICF-01 and 07-06/12 remain historical Proposed Freeze inputs, not a claim that all
G7/G8 protocol or durability decisions have been accepted or implemented.

Shell uses existing controls, readback, selection, text and resource APIs. New
subscriptions provide operation and coarse state notifications. Notifications run
only from explicit event dispatch (also serviced by native facade frame / Web rAF),
never from pointer collection or canonical publication. Unsubscribe prevents later
delivery. Callbacks must promptly copy/transfer bytes and return; mutation/reentry
inside native callbacks rejects. Legacy construction-time `onOperation` preserves
its documented borrowed synchronous behavior for compatibility.

Axis explicitly attaches the data port before editing. The SDK retains opaque
protobuf Operations plus IDs, kind, source, before/after semantic generation and
runtime-local commit stamp. Attaching twice must not reset retained work. Encoding,
queue nodes and capacity are prepared before local canonical mutation, including
the existing explicit Intent and Undo paths. Overload rejects mutation instead of
dropping packets or waiting for disk/network. Failed preparation/aborted apply
releases its reservation. This is volatile custody, not another canonical store or
durable outbox. Axis reads packets and explicitly releases custody through an exact
operation/stamp fence after it has copied/accepted the complete prefix. Listener
success alone does not release custody. Abandon/crash still cannot preserve RAM.

Dynamic operation subscribers share this data port; subscription attaches it if
needed. All subscribers see independent ordered cursors; releasing a packet before
another subscriber reads it produces an explicit gap, never false continuity.
The data-owner application is responsible for coordinating subscribers and custody.
Queue limits are bounded configuration, not a G5 latency/performance guarantee.

Axis may report local durable/cloud synced states for exact retained operations and
a bounded window of the latest 4096 custody-released operations. These reports are external claims keyed by full
identity; Axiom does not verify database/fsync/cloud protocol or infer a document
Saved/Synced fence or resource-blob closure. The existing status projection reads
these reports; canonical bytes never contain them. Delayed/foreign/expired identities reject; Axis remains the authoritative status ledger.

Remote batches independently decode/validate/apply each packet in order, return
per-item Applied/AlreadyApplied/Rejected, preserve operation identity on retry and
never echo into the outbound local stream. No cross-operation atomicity is added.
Snapshot returns its current canonical through-commit fence; the caller still owns
documentRevision/recoveryFrontier and resource custody. Controlled close finishes
actual native composition, then rejects new canonical work and waits for retained
local packets to be released. Explicit force abandon remains separate.

Implementation ownership: LocalOperationSink gains optional prepare/abort admission
for existing local apply paths; Composition adapts its public callbacks and status;
the shared SDK Session encodes/retains packets and validates data commands; DLL and
JS only adapt subscriptions/lifetimes. No second selection, History, Document or
Scene owner. No canonical Operation format, descriptor or dependency-lock changes.

Verification must use real owners and independent exact-ID/queue/state assertions,
external Windows consumers against the DLL and actual Chrome/WASM. Synthetic input
is not physical IME/touch acceptance. Unresolved semantic decisions: none for this
bounded preview adapter; storage/protocol and cross-client Intent atomicity remain
outside its scope. Authority/verification/scope conflicts: none identified at entry.


Resource custody also exposes the existing manifest snapshot and validated opaque
resource bytes under full binding tokens, so an external data owner can enumerate
resources after restore and persist bytes introduced by import without decoding
Semantic internals. Missing/stale bytes reject explicitly. The SDK still does not
assert blob durability or silently install a network/storage provider.
# Flowchart and creation defaults

The Demo owns named board sessions and their active canvas. Each new board gets
an independent document ID and an empty Runtime. Switching keeps the previous
Runtime, its camera and local undo history. A failed initialization leaves the
current board available. The Web diagnostic host and the React Native hosts use
the same preset and control definitions. React Native can omit `documentId` for a
fresh controller. A restore requires the original 128-bit document ID.

The SDK supplies creation defaults for appearance and text. The text calls are
`text.readCreationDefaults()` and `text.setCreationDefaults({font, color})`. The
Windows wrapper exposes equivalent JSON calls on the existing Session ABI.
`font` is a resource ID from the current catalog, or `null` for the initial
document font. The font catalog identifies an optional fallback resource. The
setter validates the font and RGBA values on the owner thread while editing is
idle. The result describes a local settings update. It creates no Operation and
does not modify the document or undo history. It supplies the style for new
standalone text and a Shape's first label.

Web and React Native accept `diamond` and `parallelogram` in `selectShape`.
Shape/4 supports a label and the shared appearance fields. Stable ports use the
intersection of the outline and the four cardinal rays from its center. When
creating a connector or dragging an endpoint inside a connectable object, the
frontmost containing object supplies the attachment. A stable port within its
screen-space snap range wins. Otherwise the endpoint uses a hint for the
nearest point on the transformed outline.

Connector route codes are straight (1), orthogonal (2), and curved (3). A curved
route has a signed midpoint offset in chord lengths, in the range [-2, 2].
Selecting the curve initially uses 0.18. The central handle previews a change
locally, then submits a single Connector content operation at release. Cancel
or stale selection discards the preview. During a drag, only connectors whose
pose or attached targets move use preview routes. On release, the bounded
obstacle solver uses the committed object positions. When a valid attached port
has no clear route, the solver can use a short orthogonal path through the
obstructing shapes. It reports Ready for this path and uses the same endpoints
for creation, reconnection, display, and export.

Typed connector markers are none (1), filled arrow (2), open arrow (3), circle
(4), and diamond (5). Marker length scales with stroke width up to the available
approach. Open arrows use the greater of 16 local units or five stroke widths,
limited by that approach. Straight and orthogonal filled arrows have the
historical minimum nominal length. A typed decoration patch supplies either or both markers, and
can carry the semantic generation for an object edit. Existing boolean arrow
requests still select filled arrow or none. For the Arrow tool, sketch creation
uses an open end marker and standard creation uses a filled end marker. An
explicit tool end marker takes precedence. Drawing defaults use the same
command with no object ID. Appearance patches can set the existing stroke cap
to butt (1), round (2), or square (3), including round caps for dotted strokes.

The additive registry is `schema/axiom/v1/registry/flowchart_v1.yaml`.
Snapshots containing Shape/4, curved Connector/2, or extended markers declare
`flowchart-v1`. A reader without that capability rejects the snapshot.
Legacy shape/connector values keep their existing encodings and routing codes.

Scene JSON is an SDK interchange view, not an Axis checkpoint or storage
format. Its generated local Operations use the existing custody and Axis path;
the host still owns resource bytes and must establish local or cloud durability
separately. See `sdk/api/scene-json.md` for explicit supported content and
partial batch recovery.
