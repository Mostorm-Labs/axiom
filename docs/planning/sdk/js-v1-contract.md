# JavaScript SDK API v1 implementation contract

The user prioritized a complete independently consumable JS SDK over the
remaining Windows sample. This versioned contract binds that implementation
to the existing public RuntimeComposition, RuntimeFacade and WebRuntimeAdapter
owners at `fc536ad0586d58834d7abec0caeee1ea177ab9d2` plus the existing local
SDK integration work. It does not change native ABI, semantic schema, dependency
locks, expected-value corpora, global registries or the deferred D07 OOM work.

The public source lives in `sdk/web/`, with an ES module factory, matching
TypeScript declarations and a modular WASM engine. Each instance owns a fresh
engine, document and input lifetime. Application HTML IDs, toolbar state, globals
and sample `_sdk_*` exports are not dependencies of the public module.

Web builds advertising `interactionMode: 1` accept creation-time `view`,
`inspect`, or `edit`; omission means `edit` and invalid values reject before
input starts. The Runtime owns the mode and its local selection/write policy.
`view` has no local selection, while `inspect` uses native selection geometry
and readback without editing handles or local document writes. Web command
rejections use `PERMISSION_DENIED`; remote and replay ingress remain distinct.
The policy intersects existing permissions and object restrictions, and does
not provide server authorization. State notifications are coarse: a host reads
selection bounds again on notification, including when generation changes but
the selection revision does not. This release does not support mode changes on
a live Runtime.

The Web Runtime optionally exposes `setShapeClickSize({width,height})`, a
serialized owner-thread session setting for ordinary shape clicks. Dimensions
are finite board units in the inclusive range 1–1,000,000; malformed values
reject with `INVALID_ARGUMENT`, and an active creation rejects with `BUSY`.
The applied setting defaults to 240 × 160 for each new Runtime and affects the
hover, contact preview and commit together. It creates no Operation or History
entry and does not alter dragged shapes, linked shapes or other tools. Its
Promise resolves when the setting is applied; it is not a commit, presentation
or durability receipt. Hosts can detect the method before calling it on older
packages, which retain their existing default.

Web builds advertising `templateTextDefaults: 1` accept optional `fontSize`
(finite, > 0 and <= 65536 board units) and `stickyColor` (RGBA components in
0–1) in `text.setCreationDefaults`. These affect respectively newly created
standalone text and a newly empty sticky label; existing text is unchanged.
The required font and color fields retain their original meaning. Older builds
reject unknown fields, so omit these additions unless the feature is present.

Web builds advertising `initialDocumentBackground: 1` provide
`initializeDocumentBackground(background)`. The host must positively identify a
new document, attach operation custody first, and call before edits, restoration,
replay or remote operations. The validated change is an ordinary published local
Operation but creates no History entry; Axis remains responsible for durability.
This method cannot infer whether an empty document ID is an old document. A later
user-initiated `setBackground` remains an undoable document edit.

Web builds advertising `quickConnectorAppearance: 1` provide
`captureQuickConnectorAppearance()`: it captures the current creation appearance
for future quick-expansion connectors without mutating a document or adding
history. Set the desired connector appearance and existing connector routing and
marker defaults before capture, then select the desired next tool; capture again
when the user changes the connector appearance. Routing and marker defaults
continue to be owned by the existing connector setters. With no capture, legacy
quick-connector behavior is preserved. Calls execute on the Runtime owner thread,
reject while creation is active, and the setting lasts for that Runtime session.

The optional `stickyCreationPreviewOpacity: 1` capability adds `setStickyCreationPreviewOpacity(number | null)`. A finite multiplier in `[0,1]` affects only the complete transient creation preview, including the fold; `null` restores the unconfigured behavior. It does not alter canonical appearance, text, history or persistence and does not represent default color provenance. Invalid values reject with `INVALID_ARGUMENT`; configuration during creation rejects with `BUSY`.

The optional `shapeCreationPreviewOpacity: 1` capability exposes `setShapeCreationPreviewOpacity({strokeMultiplier, fillMultiplier} | null)`. Each finite multiplier is in `[0,1]`; `null` restores the unconfigured session behavior. The setting affects ordinary shape hover and drag preview paint and never changes canonical style, operations, document data, or other tools. The Promise resolves after session configuration; invalid values reject with `INVALID_ARGUMENT`, and an active creation rejects with `BUSY`. Older builds can be detected by method presence.

The optional `shapeTypeChange: 1` capability provides an independent selected
Shape read and a stamped owner-thread change command; see the Web SDK README
for the five kinds, no-op behavior and errors. Stamps bind Runtime/lifetime,
document, original object/kind, selection and semantic generation. A mutation
is one undoable Operation, not a durability acknowledgement. The appended
semantic Operation and dormant-corner snapshots require compatible readers.

- All Id128 values retain 32 lowercase hexadecimal digits. All uint64 revisions,
  stamps and tokens use decimal strings. Unknown enums and malformed values
  reject; they do not select a fallback object or primary-only operation.
  The bridge enables the locked Semantic SDK's `-fexceptions` model at compile
  and link, so validation exceptions reach the JSON error boundary. Integer
  and byte-array decoding checks bounds before narrowing. This does not qualify
  the deferred global allocation-failure sweep.
- Commands serialize on the JS owner thread and inspect the existing Runtime
  receipts. Admission is not application or presentation. A resolved mutation
  does not acknowledge storage or network durability.
  When animation frames stop, waiting terminal receipts also drive the existing
  owner pump by timer. This does not promise progress while a browser freezes
  all execution, or imply presentation or durability.
- DOM pointer/composition facts reuse the existing collectors. Composition is
  committed only on native result facts. Timeout leaves a rejected/pending
  completion; no synthetic commit is created. Runtime owns geometry, layout,
  gestures, canonical objects, operation planning and History.
- Multiselection submissions carry the caller's captured complete stamp and
  explicit eligible list. Unknown permissions reject. Local single-user permission
  must be configured explicitly. Excluded objects and stale observations are
  preserved in readback and receipts.
- Snapshot capture reads committed state in `view`, `inspect` and `edit` using
  the externally supplied checkpoint revision/frontier. The host authorizes
  export. Capture excludes local selection and temporary overlays, preserves
  history and pending operation custody, and never finishes text editing. Restore
  creates a new owner and verifies the checkpoint binding; History is not restored.
  Remote operations go through the canonical remote owner and do not echo as local
  changes. Operation bytes delivered to JS are owned copies.
- Resource delivery retains the full binding token and validates bytes through the
  existing owner. An external manifest can initialize resources on a fresh
  document. The external font import increment below registers individual faces.
- The application owns DOM placement, file/database/network storage, synchronization
  policy and durable-close coordination. SDK close removes input listeners and
  borrowed surface state only after Runtime close succeeds. Forced browser teardown
  cannot guarantee asynchronous composition or persistence completion.

Required proof: strict Emscripten build with locked SDKs; a freshly copied
outside-repository, JS-only browser consumer exercising the real engine, isolated
instances, input, readback, History, text, document/operation channels and rejection;
TypeScript positive/negative consumers; packaged assets with the same factory,
engine, WASM and collector modules. Physical IME/touch results and stable
release acceptance remain separate evidence. Do not claim stability from merely
enumerating declarations or a successful synthetic test name.

The Web facade accepts `RuntimeOptions.onStartupProgress` for the main WASM
only. Each factory invocation owns its observer and emits caller-owned values
on the Web owner thread. Each `loading` event reports `decoded` response bytes
as the compiler consumes the response stream (coalescing intermediate updates
and keeping `decoded.loadedBytes` monotonically non-decreasing across
Emscripten's normal fallback) separately from `transfer` (`WasmTransferProgress`),
which reports network-transferred WASM body octets without HTTP header or TLS
overhead. During streaming before Resource Timing completes, or when transfer
origin/size cannot be confirmed reliably (such as cross-origin responses without
`Timing-Allow-Origin`, Service Worker interceptions, or custom `fetch`
transports), `transfer` reports `source: 'unknown'` with `null` byte counts; it
never estimates wire bytes from decoded bytes or infers network delivery from
`Content-Length`. Confirmed HTTP cache hits and `304 Not Modified` revalidations
reusing a cached body report `source: 'cache'` with `0` transfer bytes while
`decoded` continues to report bytes read from the stream. Confirmed network
transfers report `source: 'network'` with observed `encodedBodySize` at body
completion. It emits `initializing` once at a successful end of the body. The
factory Promise still reports startup success or failure. Observer errors use
`EVENT_LISTENER_FAILED`. The matching package embeds the uncompressed WASM hash
and size. An exposed `X-Axiom-Wasm-SHA256` response header can select
`decoded.totalBytes` for compressed delivery. Unknown or inconsistent totals are
represented by `null`.

Web display continuity correction: Shell chrome overlays the mount rather than
participating in its layout. Continuous mount resize observations are coalesced
for 120 ms; drawing layers keep their previous logical pixel size and top-left
origin during that interval. The next pointer Down flushes pending metrics before
the shared collector translates coordinates. Actual resize/rebind still follows
the Runtime-owned paired provider transaction and generation validation, with no
implicit camera change. Retained pixels are disposable display feedback until a
qualified presentation of the new binding. Close cancels pending resize callbacks
and restores the mount's previous inline overflow. No public API or semantic schema
change is introduced.


Image export extension (preview.4): `exportImage` is a queued read-only capability;
it does not call text finish or schedule live presentation. Requests/results and
limits are defined in `image-export-v1-contract.json` and `sdk/web/README.md`.
The Runtime owns canonical frame preparation and the shared renderer. The root
facade returns an owned byte copy and value metadata only. Demo Blob/download
behavior remains in the Shell. This extension adds no canonical operation or
consumer-visible rendering owner and does not retroactively change published
preview assets.


Object clipboard v1 and live partial erase increment: see `../object-clipboard-and-live-erase-v1.json` and `sdk/web/README.md`. Root JS synchronous Copy returns owned opaque bytes and an owner-bound full Stamp; queued Cut/Duplicate/Paste retain the full captured basis. The shared Runtime owns identity remapping, hierarchy, resource validation, atomic History and publication; the Demo owns OS clipboard/key translation only. No Semantic Operation schema or conflict protocol changes.


Version identity increment (0.4.4): the existing read-only `version` Session command
returns `sdkVersion` as X.Y.Z.Build, `sdkSemver` as X.Y.Z and lossless numeric
`buildNumber` (0 for local builds, positive for release builds). Root JS exports
SDK_VERSION, SDK_SEMVER and SDK_BUILD_NUMBER; generated wrappers/declarations and
engine must match. This adds value metadata without exposing Runtime owners,
changing DLL exports, buffer lifetime, owner-thread/reentrancy or receipt semantics.
See sdk/VERSIONING.md for immutable npm/tag and build lifecycle rules.

### Board color mode

`readBuildInfo().features.boardColorMode === 1` advertises a local view
setting. `readBoardColorMode()` returns `'light'` (authored colors, the
default) or `'dark'`. `await setBoardColorMode(mode)` returns the applied
mode on the owner queue. Both methods return Promises on the Controller.
A successful write acknowledges the setting. Pixels follow on the next
presentation. Repeating the same mode is idempotent. Unknown values reject
with `INVALID_ARGUMENT` and leave the current mode intact.

Dark mode maps HSL lightness `L` to `1 - L` for every authored paint before
opacity, coverage and blending. It preserves hue, saturation and alpha.
For normalized RGB, add `1 - max(R,G,B) - min(R,G,B)` to each channel.
For example, `#474747` becomes `#B8B8B8` and `#0A3EDB` becomes `#2458F5`.
Colors at 50% lightness stay unchanged. The same transform converts a
displayed picker value back to the authored value for SDK commands.
This applies to paper, pattern paint, vector fills, outlines, text, table
cells and grids, captured ink and live ink (including a fixed tint).
Raster image pixels, editing handles and host chrome keep their own colors.
The Shell chooses whether its theme controls the mode.

This setting works in read-only views. It survives surface reattachment.
A new Runtime, including one restored from a Snapshot, starts in light mode.
Background, brush and object reads, incoming and outgoing Operations,
Snapshots, History and exported images use authored colors. Changing the
mode does not finish text editing, change the selection or move the camera.
Existing close, owner-thread and non-reentrancy rules apply.

### Eraser diameter and ink-only clear

`readBuildInfo().features.clearInk === 1` advertises the additive v1 capability.
`Runtime.readState()` and the asynchronous Controller state include numeric
`eraserDiameter` (logical pixels) and `inkStrokeCount` (committed vector and dab
stroke objects, including off-screen strokes). An omitted diameter in
`setEraser({mode, diameter})` retains the previous setting. The Demo chooses
24 px on first use and offers 24, 40, 56, 72 and 80 px. These presets do not
restrict the SDK's existing positive, finite diameter range.

`clearInk(): Promise<CommandResult>` takes no arguments. It operates on the
active Runtime document independently of selection, visibility of the viewport
and tool. A nonempty clear commits a single DeleteObjects operation with a
RestoreObjects inverse. This preserves non-ink content and other documents.
An idle clear with no ink succeeds without an operation or history entry.
Active contacts, competing edits, locked or non-writable ink, and delete
closures that include non-ink objects prevent the clear. A rejected operation
does not partially clear ink. Presentation and external durability remain
separate from the ordinary control receipt. No new handle or byte buffer
crosses the v1 boundary.

### Live ink preview color

`readBuildInfo().features.inkPreviewColor === 1` advertises the live ink paint
setting. `diagnostics.readInkPreviewColor()` returns an owned normalized
`[red, green, blue, alpha]` tuple or `null`. The default, `null`, uses the
same color, color alpha and brush opacity as the committed stroke, captured
when the brush contact started. A fixed color uses its own alpha as the
preview opacity. Each component of a fixed color must be a finite
number in [0, 1]. `diagnostics.setInkPreviewColor(color)` returns the applied
value with Runtime float precision. It updates an active brush preview on its
next presentation opportunity. The return value acknowledges the setting.

Web Runtime reads are synchronous and writes use the owner queue. Web and
React Native Controller calls return Promises. The native owner-thread bridge
uses `{"command":"diagnostics","action":"readInkPreviewColor"}` and
`{"command":"diagnostics","action":"setInkPreviewColor","color":null}` with no
binary payload. Successful replies carry `value`. Invalid colors reject with
`INVALID_ARGUMENT`. Existing attachment, close, reentrancy, and native
response buffer ownership rules apply. The Windows C++ wrapper exposes
`readInkPreviewColor()` and `setInkPreviewColor(color)` through `axiom_call`.

The setting belongs to the Runtime instance and survives a surface rebind.
A fresh Runtime, including one opened from a Snapshot, follows the brush paint.
Brush settings, committed strokes, Operations, Snapshots, image exports and
History are unaffected. Laser and eraser feedback retain their tool paint.
Separate host-owned ink surfaces such as Windows InkPresenter retain their
host paint.

### Skia preview hold after presentation

`features.inkPreviewHold === 1` enables `diagnostics.readInkPreviewHoldMs()`
and `diagnostics.setInkPreviewHoldMs(ms)`. The value is an integer from 0 to
1000 milliseconds. The Windows native view defaults to 250. Other hosts
default to 0. Zero hides the preview at the matching presentation receipt.
Each opaque brush stroke uses the value at handoff, independent of pen-up
and platform ink timing. Previously scheduled strokes keep their deadlines.
Transparent strokes skip the hold to prevent double compositing. Camera
changes, editing and surface loss may end a hold early.

The setting belongs to the Runtime and survives surface rebinds. A new
Runtime starts with the host default, including when loading a snapshot.
The hold does not delay document commits or presentation receipts. It
does not change brush settings, history, snapshots or exports.

Read and write follow the live ink color threading and ownership rules.
The native commands use `{"command":"diagnostics","action":"readInkPreviewHoldMs"}`
and `{"command":"diagnostics","action":"setInkPreviewHoldMs","ms":500}`.
Both return the applied integer in `value`. Invalid times and binary payloads
reject with `INVALID_ARGUMENT`. A write acknowledges the setting only.

CPU Worker candidate ordered editing (local unpublished development):
`RuntimeState.pending` is an optional owned read-only value snapshot. It contains
at most eight intents with decimal-string runtime/lifetime/serial tokens, kind,
phase, object IDs and dependency serials, plus pending selection bounds. It
contains no ObjectRecord, Scene, path, native handle or mutable store. The normal
OFF build may omit it or return an empty intent list. Canonical `objects`,
`generation`, `lastCommit`, DataPort packets and existing typed object reads never
include an uncommitted created object; canonical selection reads are empty or
unavailable for that pending selection. `pending.selection` describes its visible
HUD. Selection and presentation revisions do not assert canonical commit.

Mutation promises remain pending until the owning Runtime applies the actual
ordered intent or reports its terminal failure. Their short owner admission is
serialized independently of waiting for commit. Pointer, wheel, navigation and
frame/Worker pumps continue while these promises wait. Undo/Redo are ordered
History actions; admission establishes a temporary dependency barrier that returns
Busy for subsequent canonical-dependent writes until the History action finishes.
Read, navigation and tool selection stay available. Remote/replay return Busy
without applying while local intents are pending; callers retry the same IDs.

Image import preserves existing manifest-then-Insert semantics: registration
failure inserts nothing; Insert failure after successful manifest registration may
leave an unreferenced resource and rejects the promise. No cross-Operation atomic
rollback is claimed. Snapshot has an independent 128 MiB whole-message envelope;
encode and decode share it, while Operation 32 MiB, ObjectRecord 16 MiB and existing
collection limits remain. Unsupported or oversized capture does not return a
successful restorable document. This is not a 1M-object scale acceptance.

本地未发布编译的逻辑版本保持 `0.4.3`，Build 为 `0`；root `SDK_VERSION`、`Runtime.version` 和 `readBuildInfo().sdkVersion` 显示 `0.4.3.0`，`readBuildInfo().version` 与 npm `version` 保持三段，npm `buildNumber` 为数值 `0`。此元数据不构成发布或正式 Gate 通过。

Release integration 0.5.0: the preceding 0.4.3.0 candidate build note is historical.
Current SDK identity follows sdk/VERSIONING.md and the 0.4.4 version metadata contract.
Private pending CPU editing remains build-profile controlled; the 0.5.0 Web
release explicitly enables it. Native platform release profiles retain OFF. PendingLocalState is an additive read-only DTO.

Paper background increment adds `parchment` (mode 4) and `notebook` (mode 5)
to `DocumentBackgroundV1`. Color validation, complete replacement, owner-thread
admission, receipts, History and remote conflict checks follow
`background-v1-contract.json`. Operation payload 19 and Snapshot field 11 keep
their encodings. Paper snapshots require `document-background-v1` and
`paper-background-v1` (reader bit 4096). A reader without paper mode support
rejects those Snapshots and Operations. Modes 1–3 retain their wire semantics.
The JS facade and the Windows Session advertise `paperBackground: 1` and use the
existing background commands and DTO fields. The shared renderer owns the fixed
world-space grain and rules. The demo owns the initial palettes, and export's
`includePattern` controls paper grain and ruling together.

Selected Shape toolbar readback adds `TextSnapshot.hasText` on the existing
text snapshot and token lifetime. It reports the active editor projection, or
the selected Shape label when the editor is closed. The Shell projects the
existing world selection bounds with the submitted viewport transform. Style
and text commands keep their existing selection stamps, scopes and receipts.


### External font import

For custom fonts, the host owns the files, download and persistence. Web and RN use `text.importFont` and the
Windows and native C transports accept the same `text/importFont` command.
The shared Runtime verifies the face before committing a ResourceManifest
operation, derives its ID from the bytes and optional fallback ID, and binds
bytes through the existing provider. Existing format and creation-default
commands use that ID. Reimport at restore reuses the manifest entry; no new
data schema, rendering owner or native export symbol is required.
See `sdk/web/README.md` and `sdk/native/host_contract.md` for request bounds,
result values and ownership.

### Managed fonts

The SDKs advertise `managedFonts: 1`. The shared Session startup binds
the embedded Noto Sans Latin Regular and Excalifont Regular faces through
the Runtime resource provider before edits are admitted. Noto Sans Latin is
the initial creation face. This produces no canonical edit or Undo entry.

The typed Web Runtime and async Controller expose `fonts.list()`,
`fonts.load(key, options?)` and `fonts.load(options?)`. The common catalog
owns the exact 1.6.0 IDs and descriptions. Canonical entries and retirements
take precedence when resolving IDs. Replay and snapshot validation can
resolve well-known implicit font references while preserving the authored
manifest and checkpoint digest. An explicit 2.x import is recoverable if its
descriptor and derived ID match the pinned face and optional fallback.

Restoration targets the current committed text, shape labels and table cells.
SDK transports plan the missing bindings, then verify bytes and update the
existing derived text presentation. They leave formatting and History alone.
Web reads version-matched assets under `assetBaseURL/fonts/`. Readiness is
local to each Runtime. A successful byte cache hit can proceed directly to
binding. Progress is per face and reports decoded byte lengths and a nullable
decoded total. See `sdk/web/README.md` and the native host contract.

Scene JSON v1 adds owned value DTOs and asynchronous `exportSceneJson`,
`importSceneJson` and `applyScenePatch` calls. The complete supported subset,
basis lifetime, resource, ordering and partial-result rules are in
`sdk/api/scene-json.md`. Inputs are copied before queued work, results are owned
values, and a basis is tied to its SDK owner, document, target and generation.
Calls use the existing Runtime/Operation owner; a commit is not a durability or
presentation acknowledgement. No internal document or Scene object is exposed.

The Web root also exports synchronous `validateSceneJson(value): true`. It
checks the same bounded interchange validation used by the coordinator and
throws `AxiomError` with its validation code and details. The call does not
mutate the input, allocate an SDK handle, consult a Runtime, resolve fonts, or
guarantee that a target can import the scene; import retains its own complete
validation, basis, resource, receipt, and partial-failure rules.

## Session navigation

See [pan constraints and canvas bounds](viewport-navigation.md) for controls, compatibility and examples.
