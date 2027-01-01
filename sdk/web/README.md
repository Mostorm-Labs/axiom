# Axiom JavaScript SDK

## Interaction mode

Choose the local interaction mode when creating a Web Runtime or Controller:

```js
import {createRuntime} from '@mostorm/axiom';

const runtime = await createRuntime({
  mount,
  documentId,
  permission: 'localSingleUser',
  interactionMode: 'inspect',
});
await runtime.selectTool('select');
const selection = runtime.readSelection();
```

`view` permits navigation and has no local selection. `inspect` permits the
native point and region selection tools and readback, with selection outlines
but no editing handles. `edit` retains existing editing behavior and is the
default when the option is omitted. Unknown values reject with
`INVALID_ARGUMENT`. The mode is fixed for the lifetime of the Runtime; close
and recreate it when the host changes modes. `readState().interactionMode` and
state notifications report the configured mode. The matching engine advertises
`readBuildInfo().features.interactionMode === 1`; an older SDK that does not
recognize this option cannot provide this protection.

Interaction mode is an additional local restriction, not a document or server
authorization system. `permission` and `multi.setPermission()` configure the
existing multi-selection permission context and are not a global read-only
switch. Changing that context never enables writes in `view` or `inspect`;
`edit` still observes existing permission, object lock and tool checks. The host
and collaboration service remain responsible for document access and external
operation authorization.

In either read-only mode, local document writes, undo and redo reject with
`PERMISSION_DENIED` through SDK commands and do not consume history. Navigation,
readback, snapshot capture and restore, resource delivery and explicitly submitted external
remote/replay operations remain available. Selection is local; the host decides
whether to share it. `copySelection()` retains its existing permission and object
checks; the host decides whether to transfer its returned bytes to a clipboard.
`subscribeState` is a coarse notification: on notification,
call `readSelection()` for the current roots and bounds. An external deletion
removes deleted roots, and an external move updates the bounds; external
operations are not published as local edits. A move may change bounds and
generation without changing `selectionRevision`, so consumers should not use
that revision alone as their geometry invalidation key.

Text creation defaults accept optional `fontSize` (finite, greater than zero and
at most 65536 board units) for new standalone text, and `stickyColor` (RGBA in
0–1) for a new empty sticky label. Omission preserves the prior behavior; these
settings do not rewrite existing text. Check
`readBuildInfo().features.templateTextDefaults === 1` before sending these
fields to an older SDK. Continue to supply `font` and `color` as before.

For a positively identified new document, after attaching Axis operation
custody and before editing, `initializeDocumentBackground(value)` applies a
validated background as a published local Operation without adding an Undo
entry. It rejects a restored or replayed session, an unattached Data port, a
repeat call, or a nonempty/edited document. The promise confirms Runtime
application, not local durability; the host must persist the published
Operation. Never call this on a legacy document simply because template
metadata is absent. Check `features.initialDocumentBackground === 1` before
calling on mixed SDK versions; the ordinary `setBackground` remains undoable.

To use a connector appearance for quick expansion independent of the selected
source object, select the arrow tool, apply its desired `appearance.setDefaults`
patch, then await `captureQuickConnectorAppearance()`. Existing
`setConnectorRouting` and `setConnectorDecoration` configure the route and
markers; switch back to the desired shape tool afterward. The captured style is
session-local, does not modify existing objects, and the usual uncaptured
behavior remains unchanged. Check `features.quickConnectorAppearance === 1`
on mixed SDK versions. The capture rejects while creation is active.

## Change a selected shape type

On builds advertising `readBuildInfo().features.shapeTypeChange === 1`,
`readSelectedShapeType()` returns `{objectId, kind, canChange, stamp}` for a
single selected ordinary shape; absent or unsupported selection returns null ID,
kind and stamp and `canChange: false`. An unavailable or busy selection may
have a null stamp. The supported `kind` strings are `rectangle`, `ellipse`,
`triangle`, `diamond`, and `parallelogram`. The read is independent of
`readShape` and supports styled and labelled shapes.

If `canChange` and `stamp` are present, call
`await runtime.changeShapeType(kind, stamp)`. A changed result is
`{ok:true, changed:true}`; selecting the same kind returns `changed:false`
without an Operation or History entry. The stamp is opaque, belongs to that
Runtime, and binds the document, object, original kind, selection and semantic
state. A stale or different selection rejects with `STALE_SELECTION`, a stamp
from another JS Runtime with `WRONG_RUNTIME`, malformed arguments with
`INVALID_ARGUMENT`, and an unavailable/locked/busy edit with
`SHAPE_CHANGE_REJECTED`. Re-read after any change or failed command. The call
is serialized on the Runtime owner thread; a successful changed result means
Runtime application, not Axis durability or presentation. Persist published
Operations through the existing data port.

Existing objects keep identity, geometry, text, style and attached connector
records. An authored corner radius remains dormant on non-roundable shapes and
returns when changed back. New kind Operations require a compatible reader;
older SDKs reject their replay. Snapshots with dormant corners require the new
reader capability. Controller transports use the same methods, with an awaited
read. Consumer applications must not emulate this feature by delete/recreate.

## Shape click size

The optional `await runtime.setStickyCreationPreviewOpacity(value)` sets the session-only opacity multiplier for a new sticky preview (hover, contact, and drag), including its folded corner. A finite number in `[0,1]` is applied once to the whole preview; `null` restores the existing hover and drag behavior. It does not change the committed object, data, history, or other tools. Invalid input rejects with `INVALID_ARGUMENT`; changes during creation reject with `BUSY`. Detect support with method presence or `readBuildInfo().features.stickyCreationPreviewOpacity === 1`. This is a preview capability only and does not identify automatic or manually selected colors.

The optional `await runtime.setShapeCreationPreviewOpacity({strokeMultiplier, fillMultiplier})` configures ordinary shape hover and drag previews for this Runtime. Both values must be finite numbers in `[0,1]`; each multiplies the effective stroke or fill alpha once, independently of the object's own opacity. Pass `null` to reset to the unconfigured behavior. The setting does not affect other tools, committed styles, document history, or other sessions. Invalid input rejects with `INVALID_ARGUMENT` and changes during an active creation reject with `BUSY`. Detect older packages with `typeof runtime.setShapeCreationPreviewOpacity === 'function'`, or check `readBuildInfo().features.shapeCreationPreviewOpacity === 1`.

`await runtime.setShapeClickSize({width: 240, height: 160})` sets the size in board units for subsequent clicks with the rectangle, ellipse, triangle, diamond, or parallelogram tool. Each dimension must be a finite number from 1 to 1,000,000 inclusive; invalid input rejects with `INVALID_ARGUMENT`. A change during an active creation rejects with `BUSY`. The setting belongs to the current Runtime session, defaults to 240 by 160, and does not change dragged shapes, linked shapes, other tools, existing objects, document data, or history. Call it after `createRuntime` and await it before selecting or using a shape tool. The returned Promise resolves after the setting is applied, not after a document commit. The call is serialized with other Runtime commands and rejects after close.

Older packages do not have this method; hosts supporting both versions can test `typeof runtime.setShapeClickSize === 'function'` before calling it. Without the method the old default remains 120 by 80.

## Programmatic round ink

On an initialized Runtime with `permission: 'localSingleUser'`,
`submitStroke({brush, samples})` submits one round native stroke. `brush` is
`{size, color, opacity?, roundMode?, pressureSource?}`: size is positive and
at most 4096 document units, color is RGBA in 0–1, opacity defaults to 1,
roundMode is 1 (regular) or 2 (handdrawn, the default), and pressureSource is
1 (simulated, default) or 2 (device). Samples contain finite document-space
`x`, `y` with absolute value at most 1e7, integer `tMs` in nondecreasing order and optional pressure in 0–1;
device pressure requires pressure on every sample. `tMs` is bounded by
18446744073709. The whole JSON request must fit the transport's 1 MiB limit;
the Runtime additionally caps a stroke at 262144 samples. Other presets are
not accepted by this interface yet.

`erasePath({points, diameter})` accepts 1–8192 document-space `[x,y]` points
with finite coordinates of absolute value at most 1e7 and a positive diameter
at most 4096. It returns `changed`, affected object IDs, and a commit only when
the document changed. A locked hit rejects the command as a whole. For
textured strokes hit testing may conservatively reject a locked candidate.

Calls copy arguments before queuing; they do not change the current tool,
brush, selection or text session. Active competing work can reject with
`BUSY`; unknown permission rejects with `PERMISSION_DENIED`; malformed inputs
reject with `INVALID_ARGUMENT` or the transport-level `INVALID_REQUEST`.
Publication admission or other failures reject. The returned operation ID and
runtime-local commit stamp confirm Runtime application only; presentation and
Axis local or cloud durability must be tracked separately. Calls run on the
SDK owner thread and cannot be reentered from a native callback.

`createShape({kind, bounds, style?})` creates a root rectangle, ellipse,
triangle, diamond or parallelogram using document coordinates. Bounds are
`{x, y, width, height}` with finite coordinates of absolute value at most 1e7
and positive dimensions at most 1e7. Style accepts optional `fill`, `stroke`,
`fillEnabled`, `strokeEnabled`, `strokeWidth` and `opacity`. Omitted style
uses fixed SDK defaults, independent of the selected tool and appearance.
For shapes, disabling a stroke keeps its editable color and width, and
disabling a solid fill keeps its color. A later `styleObjects` patch can change
the hidden values or enable them again without resupplying them. See
`api/scene-json.md` for older reader compatibility.
The result contains the new object ID and the same Runtime-only commit receipt.
This creates a native shape without changing selection or text editing state;
use `createConnector` with object IDs to bind endpoints.

For `createShape`, `createTextObject`, and `submitStroke`, callers may provide
`objectId` and `generation` together. The Runtime rejects a stale generation and
rejects an ID already present; it does not treat a repeated creation as success.
Without either field, the Runtime allocates an ID as before. Connector creation
also accepts a generation with an explicit ID. This is a Runtime commit fence,
not a durable retry receipt; after an uncertain result, inspect the document
and reconcile the requested ID before retrying.

`readShape(id)` reads the supported root shape subset from canonical state and
returns its generation, local transform, kind, dimensions and simple appearance.
`readRoundStroke(id)` returns the canonical compact stroke seed, brush and
effective-pressure knots and local transform. These reads reject unsupported
properties, hierarchy or erase masks instead of discarding them. The returned
values are owned copies. `insertRoundStroke` accepts those round-stroke values,
an explicit `objectId` and current `generation`, and commits a native stroke
through the existing Operation and History path. It rejects an existing ID or
stale generation; it does not implement a scene-level retry or merge protocol.

`exportSceneJson()` returns `{basis, generation, scene}` from canonical root objects;
`readSceneBasis()` obtains the target document and Runtime identity fence.
`importSceneJson(scene, {basis})` performs an additive import;
`applyScenePatch(changes, {basis})` applies explicit before/after changes.
`importSceneJsonAtomic` and `applyScenePatchAtomic` provide a separately
advertised, single-Operation path for supported root shape additions. Check
`readBuildInfo().features.scenePatchAtomic`; unsupported changes reject rather
than falling back to the incremental methods. See `api/scene-json.md` for the
exact subset and commit semantics.
The versioned format, supported subset, resource rules, ordering, failure
receipts and recovery procedure are specified in
`api/scene-json.md` and `api/scene-json.schema.json`. These calls reject unsupported
content rather than omit it. Export is fenced by one Runtime generation, and
each imported or patched item is a separate Runtime Operation. They do not
replace `.axiom` or make an Axis durability claim.

`createTextObject({x, y, width, content})` creates root rich text using the
available default font at 16 document units. Content is UTF-8, at most 65536
bytes and nonempty at creation. `readTextObject(id)` returns its content and
generation; `updateTextObject({objectId, content, generation})` replaces the
whole text, preserving its first run's style and paragraph alignment. An empty
replacement is allowed. Editing the same object in an active text session is
rejected; an unrelated text session is left alone.

`queryObjects({bounds?, kinds?})` returns up to 4096 visible scene records,
their IDs, kinds, document-space bounds and world transforms, together with a
decimal generation. Bounds use `[left, top, right, bottom]`. The query rejects
instead of silently truncating if its result exceeds the limit. Use that
generation with `transformObjects({objectIds, matrix, generation})`,
`groupObjects({objectIds, generation})`, and
`deleteObjects({objectIds, generation})`. The six affine matrix components
are `[a,b,c,d,tx,ty]`, applied in world coordinates. Requests are atomic;
duplicate IDs, stale generations, locked objects, and unsupported hierarchy
combinations are rejected. A transform that changes nothing reports
`changed: false` without a commit. Deletion rejects if it would remove a
selected object or require cascading beyond the explicit IDs. Grouping leaves
the existing selection intact and rejects overlapping selected objects. These
operations do not synthesize input or alter the current tool.

`styleObjects({objectIds, generation, patch})` uses the same appearance patch
fields and validation as `appearance.patch`. Every requested object must be
eligible for every requested field, or the entire batch is rejected. Likewise,
`orderObjects({objectIds, generation, placement: 'front' | 'back'})` preserves
the relative order of its same-parent targets and rejects mixed parents. Both
report an unchanged result without a commit when no property or order changes.

`replaceImageById(bytes, mime, {objectId, generation})` replaces an existing
image while retaining its geometry and crop. It uses the normal resource
registration and decoding path and does not select the target. The content
resource must be retained by the host alongside document operations.
`updateTableCell({objectId, rowId, columnId, content, generation})` replaces a
cell's text and uses the regular font layout and automatic row-height rules.
Obtain row and column IDs with `table.read(objectId)`. An active editor on
the target rejects the call. Supply the font resources needed for the text;
missing or unavailable glyph layout can cause rejection without a commit.
For a sticky note that must not change the user's selection or open an editor,
pass `preserveSelection: true` to `createSticky`; this mode uses immediate
canonical admission and can reject while competing work is active.
`updateStickyText({objectId, content, generation})` edits its existing rich
text child, creating one lazily for nonempty content. The returned `childId`
can be passed to `readTextObject`; it is null for an empty, childless sticky.
This operation rejects a conflicting active sticky editor and preserves the
unrelated selection and editing sessions.

Versioning follows [the SDK version policy](../VERSIONING.md): `X.Y.Z` tracks
SemVer compatibility and the fourth display component identifies the build.
API/ABI and data-format compatibility are declared separately.

## NearHub legacy page import

When `runtime.readBuildInfo().features.nearhubLegacyImport` is 1, an empty,
isolated document can receive one host-decoded NearHub page. The host owns
SQLite/MessagePack decoding, assets and snapshot persistence.

```js
const abortController = new AbortController();
const report = await runtime.importLegacyJson(JSON.stringify({version: 1, rows: []}), {
  onProgress: p => console.log(p.phase), signal: abortController.signal,
});
// Or: const importer = await runtime.beginLegacyImport();
// await importer.append(batchJson); await importer.finish();
```

Append complete envelopes in source order and await each call. The SDK splits
internally; caller batches are not subject to an internal scheduling size.
There are page, row, point, index and temporary-storage budgets; a failed or
cancelled staging document must be discarded. Large inputs use a Worker and
private IndexedDB storage, which requires a secure context, IndexedDB and Web
Locks. Inspect `report.skipped` and `report.degradations` before the host saves
and verifies a snapshot. See the source integration guide for limits and status.



Import `createRuntime` from `axiom.mjs`. The SDK loads its matching modular WASM
engine and creates two canvases inside the supplied empty mount element.
Every instance has its own WASM memory, Runtime and input listeners. Serve all
files over HTTP with `.mjs` as JavaScript and `.wasm` as WebAssembly.

```js
import {createRuntime} from './axiom.mjs';
const runtime = await createRuntime({
  mount: document.getElementById('canvas'),
  permission: 'localSingleUser',
  onError: error => console.error(error.code, error.details),
});
await runtime.selectShape('rectangle');
// Native canvas input now creates shapes using the existing Runtime.
await runtime.selectTool('select');
// When finished:
await runtime.close();
```

Give the empty mount a nonzero CSS width and height. The SDK handles drawing
buffers, DPR, pointer capture, resize and WebGL context restoration.
For the standalone consumer, extract the matching `axiom-demo-web.zip`, run
`python serve.py` there and open `/example.html`. The SDK ZIP and npm package
contain the library. The Demo ZIP includes the page, server and resources.
No Emscripten or C++ compiler is required to consume the built JS package.
The distribution can also be packed locally with `npm pack --ignore-scripts`.
The Demo exposes cache profiles and `.axiom-debug` import/export from the
board's **诊断** menu. In landscape, that entry opens the **诊断** tab of
the right-hand Debug panel.

The optional pthread build uses two shared-memory threads for exact hit testing
of long partial erases on compact round and marker strokes. The editing owner
validates their results and commits one operation for the gesture. To build this
profile, use the pthread Semantic runtime as the CMake package prefix, the
matching host `protoc`, and enable `AXIOM_WEB_PTHREADS` and
`AXIOM_CPU_PENDING_ERASE` alongside `AXIOM_BUILD_JS_SDK`.
Stage the Demo with this SDK and run `python serve.py --cross-origin-isolated` in its directory.
For LAN access, also pass the host, TLS certificate and key. An embedding host
must enable cross-origin isolation with `Cross-Origin-Opener-Policy: same-origin`
and `Cross-Origin-Embedder-Policy: require-corp` in a secure context.

To select a cache profile for an SDK instance, pass
`diagnostics: {cacheProfile: 'low'}` to `createRuntime` or `createController`.
`runtime.diagnostics.readCacheProfile()` returns its effective budgets and the
list of supported profiles. `runtime.diagnostics.readCacheUsage()` returns
the bytes currently charged to the canonical and preview renderer budgets as
decimal strings. The Controller methods are asynchronous.
See the [cross-platform diagnostics contract](../../docs/planning/sdk/diagnostic-cache-profiles.md)
for limits and startup semantics.

### Default resource limits

The standard Web and native SDKs use the same resource policy for new
documents and snapshot restores. This includes Web SDKs embedded in Electron
and WebView. Platform hints, reported memory, screen size and zoom have no
effect on policy selection. An explicit diagnostic profile takes precedence.
For the implicit policy, `readCacheProfile()` reports `default` and the three
effective cache limits in bytes.

| Resource | Limit |
| --- | ---: |
| Shared managed resources | 1536 MiB |
| Reclaim unused derived data at owner service | 1024 MiB |
| Optional cache | 512 MiB |
| Single optional entry | 64 MiB |
| Pending local intents | 32 |
| Ordered eraser contributions in a transient frame | 32 |
| Concurrent work grants | 48 |
| One work grant | 80 MiB |
| Main WebAssembly linear memory | 2048 MiB |

Each renderer charges work on demand. Reclamation can release cached validation
proofs and unpinned geometry. Queued inputs, document history and in-flight GPU
resources retain their owners. Actual allocation can fail before a limit is
reached. The main module, the 64 MiB CPU worker, the host and the graphics
driver account for memory separately. An accepted input can still be waiting
for ordered commit or presentation.

### Demo sizing

The demo canvas fills the viewport; tools, properties and status float above it
and do not change its metrics. A mount resize reveals/clips the current pixels
at their existing logical scale and origin. The SDK coalesces continuous resize
observations until 120 ms of inactivity, then updates both surfaces to the latest
metrics. Starting a pointer contact flushes a pending resize before coordinate
collection. Resizing does not pan/zoom the Runtime camera or change the document.
The SDK clips its display layers to the mount and restores the mount's prior
inline overflow value on close. A retained frame bridges the buffer replacement
until qualified presentation; it does not emit a canonical completion receipt.

Its whitelist includes the internal loader; release verification exercises the
extracted npm package in Chrome as well as the ZIP. The package is named
`@mostorm/axiom`; `publishConfig` binds it to the private Nearhub registry and the
`latest` distribution tag. `private: false` enables publication; access control
is enforced by the private registry.
The public entry is `axiom.mjs` and the engine is `axiom.wasm`. Keep the
`internal/` directory, input modules, declarations and licenses alongside them.
Pass `assetBaseURL` when the host deploys the engine at a different URL.

### Observe the engine startup

Pass `onStartupProgress` to `createRuntime()` or `createController()` to update
the host while the main WASM loads. Keep the loading UI active until the
factory Promise settles.

```js
const status = document.getElementById('startup-status');
const runtime = await createRuntime({
  mount: document.getElementById('canvas'),
  onStartupProgress(event) {
    if (event.phase === 'initializing') {
      status.textContent = 'Initializing canvas…';
      return;
    }
    const {loadedBytes, totalBytes} = event.decoded;
    const progress = totalBytes === null
      ? `${loadedBytes} bytes`
      : `${Math.floor(100 * loadedBytes / totalBytes)}%`;
    if (event.transfer.source === 'cache') {
      status.textContent = `Loaded canvas engine from cache · ${progress}`;
    } else if (event.transfer.source === 'network' && event.transfer.loadedBytes !== null) {
      status.textContent = `Loaded canvas engine · ${progress} (${event.transfer.loadedBytes} B transferred)`;
    } else {
      status.textContent = `Loading canvas engine · ${progress}`;
    }
  },
});
```

`RuntimeStartupProgress` and `WasmTransferProgress` are exported from the
package root. Each `phase: 'loading'` event separates two byte pairs for
`axiom.wasm`:

- `decoded`: `{loadedBytes, totalBytes}` measures the decompressed bytes read
  from the response stream consumed by the loader. `decoded.loadedBytes` is
  monotonically non-decreasing, intermediate updates may be coalesced, and a
  known `decoded.totalBytes` matches the final `loading` count at EOF.
- `transfer`: reports actual network-transferred WASM response body bytes
  (excluding HTTP headers and TLS overhead) with an explicit `source`:
  - `'network'` with `loadedBytes` / `totalBytes` (`number | null`) only when
    confirmed from the network and reliably observable (never estimated from
    `decoded` bytes or inferred from `Content-Length` alone).
  - `'cache'` with `{loadedBytes: 0, totalBytes: 0}` when confirmed from HTTP
    cache, including `304 Not Modified` revalidation reusing a cached body.
  - `'unknown'` with `{loadedBytes: null, totalBytes: null}` whenever the
    source cannot be reliably confirmed (including in-flight chunks before
    Resource Timing completes, cross-origin responses without
    `Timing-Allow-Origin`, Service Worker interceptions, or custom `fetch`
    transports without Resource Timing).

The `initializing` event follows the completed body while the factory Promise is
still pending. Streaming compilation can already be in progress by then.
Advance the editor's UI using the host's readiness state. A startup failure
rejects the Promise, and an unrecovered transfer failure that never completes
has no `initializing` event. Observer failures are reported through `onError` as
`EVENT_LISTENER_FAILED`.

For precompressed WASM, send `X-Axiom-Wasm-SHA256` with the lowercase hex
SHA-256 of the **uncompressed** `axiom.wasm` served by that response. The SDK
embeds the matching hash and decoded size in the loader it already requests.
Use `files["axiom.wasm"]` in the SDK release manifest to configure the header
on each gzip or Brotli response for that exact artifact. For a cross-origin
`assetBaseURL`, expose the header through `Access-Control-Expose-Headers` along
with the usual CORS setup, and send `Timing-Allow-Origin` if you want
`transfer` to report `'network'` or `'cache'` via Resource Timing instead of
`'unknown'`. The SDK reports `decoded.totalBytes: null` whenever it lacks a
reliable decoded size.

**Migration from the earlier startup progress event shape:** `phase: 'downloading'`
is replaced by `phase: 'loading'`, top-level `loadedBytes` and `totalBytes` moved
to `event.decoded.loadedBytes` and `event.decoded.totalBytes`, and `event.transfer`
(`WasmTransferProgress`) now reports network body transfer bytes separately.

### Canvas fonts

New runtimes can create text immediately. Axiom embeds Noto Sans Latin Regular
(102,860 bytes) as the initial face and Excalifont Regular (190,652 bytes) for
handwriting. Both use SIL OFL 1.1. When `text.readCreationDefaults().font`
is `null`, new text uses the initial face. Startup binds both fonts locally
and leaves the document manifest, Operation stream and Undo history unchanged.

Deploy `axiom-font-assets.zip` from the matching release beside the SDK. The
archive contains `fonts/`, which must resolve under the Runtime's `assetBaseURL`.
For example, with `assetBaseURL: '/axiom/'`, the Noto CJK request goes to
`/axiom/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf`. The Web Demo ZIP stages
the same directory. The CJK faces are downloaded on demand by the SDK.

```js
const choices = runtime.fonts.list(); // { key, label, loaded } for each SDK face
const onProgress = event => {
  if (event.phase === 'downloading') {
    showDecodedBytes(event.fontId, event.loadedBytes, event.totalBytes);
  } else {
    showBinding(event.fontId);
  }
};

const {fontId} = await runtime.fonts.load('noto-sans-cjk-sc', {onProgress});
await runtime.text.format({font: fontId}); // apply to the active text editor
// For future text, use text.setCreationDefaults with the returned ID.
```

`list()` only reads this Runtime's readiness. `load(key)` binds the requested
face and its required fallback before resolving. `excalifont-xiaolai` and
`excalifont-noto` use Excalifont with different CJK fallbacks. The other keys
are `noto-sans-latin`, `excalifont`, `noto-sans-cjk-sc` and `xiaolai`.
Already-ready faces return immediately. Concurrent requests share downloads,
and verified bytes can be reused by other runtimes. A new binding still runs
for each Runtime. Progress is per font ID and counts decoded source bytes.
Totals are `null` when unavailable. Reused bytes enter `binding` directly.
Observer callbacks are optional and run independently of startup WASM progress.

After restoring a snapshot and replaying pending local or remote Operations,
start document font recovery when convenient.

```js
const {loaded, failed} = await runtime.fonts.load({onProgress});
// runtime.fonts.load() uses the same recovery path without a callback.
for (const {fontId, reason} of failed) showMissingFont(fontId, reason);
```

Recovery looks only at fonts referenced by committed text, shape labels, and
table cells and their required fallbacks. Each failure has reason
`unsupported`, `download-failed`, or `binding-failed`. Retry after fixing asset
delivery. Unknown or unavailable custom faces remain available to the existing
host import and resource APIs.

**Upgrading from 1.6.0.** Keep the original document ID and saved font IDs.
The SDK recognizes the 1.6.0 Excalifont, Noto CJK and Xiaolai identities,
including both Excalifont fallback combinations. Log-only drafts can replay
those IDs without a preceding manifest Operation. The same recovery call binds
official bytes under 2.x IDs produced by `text.importFont`. Existing text keeps
its saved IDs while the view uses local fallback and refreshes on binding.
Recovery leaves snapshots and Undo unchanged.

### Host-supplied fonts

```js
const {fontId} = await runtime.text.importFont(new Uint8Array(await file.arrayBuffer()));
await runtime.text.setCreationDefaults({...runtime.text.readCreationDefaults(), font: fontId});
```

Import supports a single-face TTF or OTF with an upright weight-400 face,
up to 32 MiB. The result contains a 32-digit lowercase `fontId` and the font
`family` read from the file. Import a fallback first, then optionally pass its
ID as `{fallback: fallback.fontId}` on the primary import. One fallback level
is supported. The same bytes and fallback ID produce the same font ID on
each target. The SDK copies the bytes at admission. Use `text.fonts()` for
the current document's existing font readback.

First import publishes a resource-manifest operation through the normal
document channel, outside object Undo. Success means the face was accepted
and its bytes are bound in this Runtime. The host owns byte persistence and
network access. After opening a document created this way, supply the same
bytes and fallback configuration to rebind the saved IDs locally. Axis can
also bind a registered resource using its current `resources.publish` token.
Invalid font files reject before registration. A busy owner or rejected
resource publication can be retried with the same input.

In landscape the primary tools and their menus sit at the top. **插入** offers
image import, and **更多工具** contains table, section, video and comment
tools. The pen tray stays visible at the bottom. Tap the active pen again for
width presets and exact input. Each pen remembers its width, and changing the
tray's ink color applies that RGB to subsequent pen choices while preserving
each brush's alpha and opacity. The map and zoom are at the lower left.
Click the zoom percentage to choose 50%, 67%, 100% or 200% around the viewport
center. The page drawer at the lower right shows the current page, comments and
sections. Each Demo board session has one page. The right-hand Debug panel
contains **参数**, **诊断**, and **绘图风格**. Use **菜单 → 导出** to output
an image.

Object properties and actions remain contextual. Creation-tool appearance
controls update new-object defaults even if a previous object remains selected. For new rectangles,
ellipses and triangles, the Demo pairs the fill with an outline of the same hue.
Choosing a stroke color in the creation controls keeps that choice for subsequent
shapes, including after switching tools. Object actions
delegate to the existing root SDK: text/cell Edit, sibling-level front/back,
Lock/Unlock, and Delete. Front/back currently requires a single selected object
and retains its parent/group. A locked selection exposes only Unlock in its
object actions; its editing properties are hidden. Global navigation/history
are separate board actions. Backspace/Delete invoke `deleteSelection` outside
text/IME, HTML inputs and modal dialogs, subject to Runtime availability.
Object Copy/Cut/Duplicate/Paste use shared Runtime clipboard v1. `copySelection()`
is a synchronous read returning owned `Uint8Array` bytes, object/root counts and
an owner-bound full selection `Stamp`; it creates no operation or History.
`cutSelection(capture.stamp)` validates the complete captured basis before one
atomic canonical deletion; write the OS clipboard successfully before calling it.
`duplicateSelection({offset:[24,24]})` and `pasteObjects(bytes,{offset:[24,24]})`
allocate all new identities in Runtime and atomically create/select new roots.
Offsets are world units; omitted offsets default to `[24,24]`. These queued
commands resolve after application, without claiming persistence or cloud sync.
`createController` exposes the same methods asynchronously.

The versioned opaque bundle includes selected subtrees, world root placement,
local child placement and exact resource descriptors. Internal connector targets
are remapped; attachments to objects outside the copied subtree become free
endpoints at their captured positions. Text paragraphs, Table axes and erase
masks receive fresh identities; sketch/ink seeds and appearance are preserved.
Paste uses the current group scope; Duplicate retains original parents. Cut uses
the canonical deletion closure (including dependent connectors); cutting a Section
removes its subtree, while the existing Delete action releases its boundary.
Locked/hidden source subtrees, active edits, stale/foreign cut stamps, unsupported
versions and invalid data reject. Clipboard v1 is bounded to 4096 objects and
16 MiB. The destination must already have matching active resource descriptors
through its resource owner. Missing image/font/brush resources reject the entire
paste with `CLIPBOARD_RESOURCE_UNAVAILABLE`; blobs are not silently substituted.
No internal object, store, codec or renderer handles cross this interface.

The Demo binds Ctrl/Cmd+C/D/X/V outside native text, HTML inputs, IME and dialogs.
Copy/Cut events use `application/x-axiom-objects` plus a version-prefixed plain-text
fallback; buttons use the browser Clipboard API. Clipboard write denial preserves
the source. Native text clipboard events retain their existing adapter path.
Cut/duplicate/paste each create one History item and follow existing operation
publication and backpressure admission. Buffers returned from Copy are independent
owned copies; Paste copies its input before queueing. All calls retain existing
owner-thread, callback non-reentrancy and close/lifecycle rules.

To install from the private registry, put the following in your application's
`.npmrc` and set `NODE_AUTH_TOKEN` in your environment. Do not commit credentials:

```ini
@mostorm:registry=https://npm.nearhub.cc/
//npm.nearhub.cc/:always-auth=true
//npm.nearhub.cc/:_authToken=${NODE_AUTH_TOKEN}
```

```sh
npm install @mostorm/axiom@0.0.1
```

```js
import {createRuntime} from '@mostorm/axiom';
```

Use a browser ESM bundler or deploy the package files with their relative layout
preserved; installing this browser SDK does not provide Node.js rendering. For
repeatable deployments, pin the exact version instead of the moving `latest` tag.
The npm package retains the Release `manifest.json` and its source/file identities.

API version 1 uses 32-character lowercase hexadecimal object IDs and decimal
strings for 64-bit revisions/tokens. Command promises resolve only after the
Runtime's result is available; this does not acknowledge durable storage.
Application callbacks are deferred and must not replace native IME results.

Local drawing tools are one-shot for shapes, lines and arrows: a successful
pointer creation switches to point selection and selects the new object. Sticky
creation opens its text editor; Table creation opens its first cell. Image import
selects the image in point mode even if a lasso was used previously. These local
interaction transitions do not run for restore, remote application or Undo/Redo.
The Demo chooses its round brush at startup; the SDK's initial brush is unchanged.

With the Text tool, a click opens an empty editor at the default 320 world-unit
wrap width. A horizontal drag shows a dashed, presentation-only box; release
opens the editor at the dragged width (minimum 24 world units). Text height grows
with its layout. Cancelling the drag creates no object or operation. An empty
editor remains a draft until actual text is inserted, including Sticky text.
Enter inserts a paragraph; Ctrl+Enter or Cmd+Enter finishes editing. Clicking
outside finishes and consumes that click. A successful finish switches to point
selection and selects the text object, Sticky parent or Table. Input-method Enter
remains owned by the IME, and pending or failed native completion does not count
as a successful finish. Text still uses the existing incremental History/Operation
path; finishing an editor does not itself acknowledge persistence.

In point selection mode, the first click selects a text-capable object. A later
single click on that selected object's body opens its existing text editor on
release: Shape labels, RichText, Sticky text and the clicked Table cell. Opening
an empty editor does not publish an operation. A selected Table also supports
clicking another cell to finish the current editor and select that cell without
editing it. Click the selected cell again to enter editing. This selection-first
rule also applies when changing cells while no editor is open. Pending native
composition must finish successfully before another cell can be selected.
Stationary clicks and up to 4 logical pixels of pointer jitter do not move or
snap the object. Dragging, resize handles, connector ports, Shift/multiple selection, locks,
Group scope and viewport navigation retain their existing priority. A browser
double-click does not restart an editor already opened by the pointer gesture.

`text.read().hasText` reports whether the active editor projection contains text,
or whether the selected Shape label contains text when the editor is closed.
`text.format` uses `formatObject` to apply formatting to the selected label
when the editor is closed. Active editing keeps its existing formatting scope.
The Demo uses the flag
to show text controls in the selected Shape toolbar. The Shell positions the
toolbar using `readSelection().bounds` and the submitted AnchorLayer transform.
While editing a group, `readSelection().groupScopeBounds` supplies the active
group's published world rectangle [left, top, right, bottom], even when no
member is selected. It is null outside a group or without a usable scene
rectangle. The ordinary `bounds` field describes selected members only.

Creation tools show a translucent default object under the mouse before pressing:
rectangles, ellipses, triangles, diamonds and parallelograms use 240×160 world units, Sticky uses 200×200,
and Table uses 2×2 cells. Click creates that default; drag specifies custom size
or Table counts. The ghost is drawn at 25% of the object's opacity using the same
shared Skia geometry and style. Runtime reserves the prospective identity/style
once and reuses them on creation; hovering publishes no operation or History.
Selection frames show four corner grips. Hover over a corner for a double-headed
resize arrow. For a rotatable selection, move about 22 logical pixels outward
along the diagonal to get a curved double-headed cursor. Drag there to rotate
about the center. The same zones apply to groups and editable multiselections.
Locked objects, Tables, Sections and image crop mode have no rotation zones.
A selected Shape, Sticky or Image has four side ports.
Hovering a port previews the connected sibling. Clicking an Image port creates a connected rectangle. Each click first checks the footprint 148 board units straight out from the source port. An empty footprint with a reachable port is reused even if an earlier sibling was moved. An occupied footprint or blocked destination port sends the new object to the nearest free slot on the established row (top or bottom port) or column (left or right port). The row or column with the most visible targets connected from that same port to the opposite port takes precedence, including targets outside the viewport. A tie favors the row or column nearest the default placement. Hover shows the planned slot, and each node and its connector form one undo step.
Image crop mode shows the crop controls. Tables expose resize handles at the boundary. Leaving the canvas/point, changing
tools, editing text, navigation or stale context removes the preview. Ghosts are
presentation only and are excluded from snapshots and image export.

`selectShape('table')` and `selectShape('section')` arm shared Runtime creation
tools. Selecting a tool creates no object. A Table click creates 2×2 cells;
dragging adds rows and columns in 120×48 world-unit cells, with a 2×2 minimum.
Creation is bounded by the existing 64-axis/1024-cell limits. Programmatic
`table.create` defaults to 2×2 when counts are omitted and retains explicit sizes. A Section click creates the
existing 320×240 default; dragging specifies its range. Preview and cancellation
are Runtime-owned, and successful creation returns to point selection.

Confirmed Table text edits automatically grow the edited row when required by
its content and padding. Rows do not automatically shrink. Text and the matching
row resize use existing operations in one atomic local intent and one Undo entry;
the existing independent remote-operation protocol and conflict guards remain.
Ordinary byte image import centers the image on the current mounted viewport,
including pan and zoom. Explicit prepared source-profile image transforms and
image replacement retain their existing semantics.

Use the view's board color mode to follow a host theme. The Demo connects
its theme button to this setting.

```js
if (runtime.readBuildInfo().features.boardColorMode === 1) {
  await runtime.setBoardColorMode('dark');
  const mode = runtime.readBoardColorMode(); // 'dark'
  await runtime.setBoardColorMode('light'); // restore authored colors
}
```

Dark mode flips HSL lightness from `L` to `1 - L` for paper, patterns,
ink, text and object paints before blending. It preserves hue, saturation,
alpha and imported image pixels. The Demo applies the same transform to
convert picker choices back to authored colors before calling the SDK.
The setting is local to the Runtime and works in read-only
views. New instances start in light mode. Brush and background values,
Undo, Snapshots, synchronization and image export retain the original colors.

Document backgrounds use complete value DTOs:

```js
await runtime.setBackground({
  mode: 'parchment', // 'plain', 'dots', 'grid', 'parchment', or 'notebook'
  color: [0.95, 0.875, 0.714, 1],
  patternColor: [0.53, 0.33, 0.17, 0.52],
});
const background = runtime.readBackground();
```

Color components must be finite numbers in `[0,1]`; background alpha must be `1`.
`setBackground` replaces the complete value through the existing owner-thread
control/Operation path. A no-op creates no History entry or outbound Operation.
Background changes participate in Undo/Redo; compensation rejects if a remote
background edit conflicts with the captured intention. Snapshots and Operation
replay retain the settings; external Data/Axis still owns actual persistence and
network delivery. Non-default settings require `document-background-v1` reader
support; older snapshots retain their white background and legacy encoding.
`readBuildInfo().features.paperBackground === 1` supports `parchment` (mottled
paper) and `notebook` (fine grain and horizontal ruling). The caller supplies
the base and pattern colors. `patternColor` tints the grain and ruling, and
alpha `0` makes either paper mode appear as solid color. The demo supplies a
warm parchment palette and a white notebook palette, both adjustable before Apply.

Patterns are anchored at the world origin. Dots, grid and notebook rules have a
24-world-unit step, thinned at low zoom. Paper grain uses a fixed repeating
texture filtered with zoom. Neither changes content bounds, selection or erasing.
Paper snapshots additionally require `paper-background-v1`. Older readers reject
paper snapshots and operations. Existing background modes retain their wire format.

The Product Shell / Axis bridge adds `subscribeOperations`, `subscribeState` and
their returned disposers. Operation subscription attaches volatile custody;
`data.readNext`, `data.release`, `data.status` and `data.reportStatus` separate byte
handoff from actual external durability/sync. Callbacks copy/transfer promptly;
after the data owner accepts the complete prefix, release through that packet.
A full queue rejects local commits. Controlled close reports `PUBLICATION_PENDING`
until custody is released. `applyRemoteOperations` reports independent mixed
outcomes, never a generic transaction or local echo. `resources.list/readBytes`
allow an external data owner to discover and retain actual resource bytes.
See `docs/planning/sdk/shell-axis-integration.md` in the source repository.

## Eraser controls

After `await sdk.selectTool('partialEraser')`, use
`await sdk.setEraser({mode:2,diameter:40})`. Mode 1 removes whole objects.
The Demo shows five dot sizes only in partial erase mode and retains the
chosen diameter when switching modes.
On builds with `sdk.readBuildInfo().features.clearInk === 1`, read
`eraserDiameter` and `inkStrokeCount` from `sdk.readState()`. Call
`await sdk.clearInk()` to remove the current document's committed vector and
dab strokes, including those outside the viewport. A nonempty clear is one
undo step. Protected ink and cascades to other objects reject the command.

## Connector editing

Choose the line tool for a free straight segment. The connector tool and quick-create ports initially use orthogonal routing with an end arrow. Each tool remembers its own settings. The Demo exposes route and arrow direction in the properties row.

A selected connector has two endpoint handles. Drag a handle to a port for a fixed attachment, to a target outline for automatic attachment, or to empty space for a free endpoint. The preview is local. Release commits one undoable change. Escape or pointer cancellation discards the preview. A plain click keeps the current binding.

`readConnector(id)` returns endpoint identities, arrow flags, routing status and two paths in connector-local coordinates. `route` connects the resolved anchors. `displayRoute` supplies the visible polyline used by the canvas and image export. Its attached ends are inset by up to four board units, limited to a quarter of the adjacent segment. Free endpoints use the supplied point. Apply the returned `worldTransform` once to map either path to board coordinates, including every parent transform. `sceneRevision` identifies the published projection. In a tight gap the two attached shapes can share a routing channel if it accommodates their painted bounds and the line width. Facing ports on the same axis can connect directly across a smaller visible gap. If another shape borders a fixed port, the bend can use the visible slot between their painted edges. An attached arrow first gives up some tip spacing to retain its normal size. An actually covered port still reports a routing warning. When an intervening obstruction shortens the last segment at an otherwise open port, the router tries a longer approach within the same avoidance budget. Two full-size arrows at the same port share their visible tip. On a multi-bend detour, an attached end without an arrow can also extend its straight run to leave room for the first rounded corner. Orthogonal connections between ports facing the same way use an outer lane with a preferred 32-board-unit lead from both ports, including when the objects align. Offset ports facing opposite ways also keep a preferred 32-unit approach when a middle lane would squeeze the arrow. The route uses the space between the shapes or goes around their outside edges when they touch. At diagonally adjacent corners it can turn on both sides of the narrow passage to preserve the terminal runs. Perpendicular ports use a single elbow when possible. When a bend would cut through an attached shape, the line can go around its far face with a three-bend route. Obstacles limit the available approach. The solver prefers a clear route. If the bounded search cannot find one, the middle of the line can cross intervening objects. It favors fewer obstacle entries, then less travel inside their clearance bounds. A valid crossing renders normally and reroutes when a clear passage opens. Orthogonal branches sharing a fixed port and facing distinct targets in the same row or column prefer a common halfway line. With enough room for both approaches, that line can pass through intervening shapes even when an individual branch could detour. Endpoint clearance still applies. Moving a shape over a fixed port preserves its binding and can produce a dashed route warning until a path opens.

`setConnectorEndpoint({objectId, side, endpoint, generation})` changes one end by ID. Pass the decimal generation from the last read and `'start'` or `'end'`. A free point uses `{point:[x,y]}` in connector-local coordinates. A fixed attachment uses `{objectId,port}` with ports 1–4 in top, right, bottom, left order. An automatic attachment uses `{objectId}` and may carry a normalized perimeter hint. Pointer drags near a fixed port use its port ID. A drop elsewhere on the outline stores a directional hint in the target's local space, so the preview and committed route land on the same edge. During a drag, small rings show the target's four ports and the highlighted ring marks the snap point. Programmatic attachments without a hint continue to face the other endpoint automatically. The receipt returns `changed` and the resulting generation. A stale generation rejects with `STALE`. A locked line or newly selected locked target rejects with `LOCKED`. The last pointer edit is reported in `endpointEdit` on the edited connector.

`setConnectorRouting` and `setConnectorDecoration({startArrow,endArrow})` with an object ID edit that line. Without an ID they update tool defaults, available through `readConnectorDefaults()`. Creating a new connection uses its common writable container. Reconnecting an existing line preserves its parent.

## Shell-owned canvas anchors

`createAnchorLayer({runtime})` returns the Web Runtime's anchor layer. Each
anchor has a nonzero Id128 and a rectangle `[x, y, width, height]` in world units.
The layer maps every rectangle into the canvas using the transform of the
submitted display, including navigation and editing feedback. `readTransform()`
returns a copy of the six CSS matrix coefficients in logical pixels, or `null`
while the layer has no display to align with.

```js
import {createAnchorLayer} from '@mostorm/axiom';

const anchors = createAnchorLayer({runtime});
const {id} = anchors.create({rect: [240, 120, 560, 315]});
const player = document.createElement('iframe');
player.title = 'Review video';
player.src = 'https://www.youtube.com/embed/M7lc1UVf-VE';
player.allowFullscreen = true;
Object.assign(player.style, {width: '100%', height: '100%', border: '0', pointerEvents: 'auto'});
anchors.getElement(id).append(player);
anchors.setRect(id, [200, 100, 640, 360]);
```

`get`, `list`, and `setRect` return copied rectangle values. `getElement` lends
the layer element for the anchor's lifetime. Put Shell content inside this
element and use `setRect` to change its position or size. Layer methods run
synchronously on the browser's DOM thread. Content is pointer-transparent by
default, while interactive children can opt into input with `pointer-events: auto`.

Anchor IDs are unique within the layer. Supply a saved `id` when recreating an
anchor, or omit it to generate one in a secure context. `remove(id)` detaches the
corresponding content. `dispose()` and a successful `runtime.close()` detach the
entire layer. The Shell owns content, permissions, and persistence. Store IDs,
rectangles, and content references alongside your document ID when persisting.
Canvas erasers affect canvas objects only. Canvas History, Snapshots, Operation
packets, fitting, and image export use the canvas document.

In the Demo's **更多工具** menu (**插入** in the narrow layout), use
`插入 YouTube` or `添加评论标记`. Click the canvas
to place the comment marker, then drag it from anywhere on the marker. Drag
the video from anywhere on its surface and resize it with the lower-right
handle or the toolbar's − and + buttons. The video toolbar offers `更换链接`
and `操作视频` to access playback controls. Choose `移动视频` to resume dragging,
or `穿透视频` in the same menu to send gestures through to the canvas. The
`缩小` and `放大` viewport buttons zoom the whole canvas and its anchors.

| Area | Public methods |
|---|---|
| Tools and style | `selectTool`, `selectShape`, `setSelectionMode`, `brushPresets`, `selectBrush`, `setInk`, `setEraser`, `clearInk`, `setAppearance` |
| Board display | `readBoardColorMode`, `setBoardColorMode` |
| Document background | `readBackground`, `setBackground` |
| View and selection | `readState`, `readBoardOverview`, `readSelection`, `panBy`, `zoomAt`, `fitContent`, `fitSelection`, `fitObject`, `resizeSelection`, `transformSelection`, `deleteSelection`, `lockSelection`, `unlockSelection`, `orderSelection`, `setSelectionVisible` |
| Managed fonts | `fonts.list`, `fonts.load(key, options?)`, `fonts.load(options?)` |
| Text and IME | `text.read`, `text.create`, `text.edit`, `text.editAtPoint`, `text.replace`, `text.select`, `text.selectAll`, caret/delete/paragraph/width methods, `text.format`, `text.importFont`, `text.fonts`, `text.fontStatus`, `text.completeComposition`, `text.finish`, `text.escape`, `text.resync`, `text.retry` |
| Image and crop | `importImage`, `replaceImage`, `resizeImage`, `readSelectedImage`, `beginCrop`, `readCrop`, `updateCrop`, `commitCrop`, `cancelCrop` |
| Containers | `createSection`, `wrapInSection`, `releaseSection`, `reparent`, `readSection`, `resizeSection`, `renameSection`, `setSectionTitleEditor`, `selectSection`, `selectSectionChildren`, `group`, `ungroup`, `enterGroup`, `leaveGroup` |
| Connectors and Sticky | `createConnector`, `setConnectorRouting`, `readConnector`, `createSticky`, `readSelectedSticky` |
| Multiple objects | `multi.read`, `multi.readValues`, `multi.setPermission`, `multi.setProperty`, `multi.setStrokeWidth` |
| Document and resources | `captureSnapshot`, `applyRemoteOperation`, `resources.token`, `resources.publish`, `resources.receipt`; startup `restore` and `initialResources` options |
| Lifetime and events | `close`; `onOperation`, `onError`, `onChange`, `onFrame` options |

For an asynchronous file chooser, capture the selected image's `objectId` and
`readSelection()`'s decimal `generation` and `selectionRevision` before opening
it. Pass those three fields as the optional third argument to
`replaceImage(bytes, mime, target)` on the same controller. The SDK copies the
bytes and target at submission. Session validates them before admitting the
replacement and returns `STALE_SELECTION` if the selection or generation has
changed. Successful replacement retains the object ID and returns it.

Section creation, wrapping and renaming accept a single line of up to 50 Unicode code points.
Read the limit from `readSection(id).titleMaxCharacters`. Invalid SDK requests reject before publishing
an Operation. Existing Section/1 snapshots and history keep their original metadata. The Demo converts
line breaks in pasted text to spaces, completes with Enter and lets the IME confirm a candidate first.

A short caption fits its text. An overflowing caption spans the Section's width and ends in an ellipsis.
A selected Section keeps the fitted caption and exposes only boundary resize handles.
The inline editor expands to show the full text. Exports use the fitted caption.
For a drawable title, `readSection(id).titleFrame` provides the displayed frame in local units.
Its affine `toWorld` maps the frame's upper-left corner into document space, including ancestor transforms.
`width` and `height` bound the header, `insetX` and `insetY` locate the text, and
`textWidth`, `textHeight` and `ellipsized` describe the visible line. `fontId`, `fontSize`,
`baseline` and `lineHeight` describe its type. Position inline controls with the submitted camera transform.
The frame is null when the Section, layout or title is unavailable.
Call `setSectionTitleEditor(id, mode, readState().selectionRevision)` when an editor takes focus.
Both `inline` and `panel` hide the boundary resize handles for the single, selected, writable Section.
An inline editor requires point selection and supplies its own glyphs. The panel editor keeps the canvas caption visible.
Release focus with `closed` and the captured revision. Releases are idempotent and scoped to the selected ID and revision.
Invalid targets and stale opens reject with a Section command receipt. Focus changes are view-local and produce
a no-change receipt without publishing an Operation. Export and snapshots use the committed caption.
Draft text stays in the shell until `renameSection` commits the metadata change.

Single-object appearance/size/transform methods reject a multiselection. Use the
explicit `multi` path for supported batch properties. To write opacity, read
`const p = runtime.multi.read()`, inspect `p.properties['3']`, obtain the user's
confirmation of its eligible/excluded scope, and submit
`runtime.multi.setProperty(3, {type:'float', value:0.5}, p.stamp, p.properties['3'].eligible)`.
A changed stamp rejects the request; refresh and retry explicitly. Unconfigured
and unavailable permission contexts fail closed.
Stamp and resource token DTOs include an instance owner tag; preserve the full
value when retaining it for asynchronous work. Another Runtime rejects it even
when native engine counters or document contents happen to match.

`zoomAt(x,y,scale)` takes a positive absolute target scale. The camera limits zoom
to 10%–300% for commands, wheel and pinch gestures, and fitting content, selections or objects.
Zoom keeps the world point under the anchor in place. Fit centers the target at the resulting scale.
`setAppearance` merges only
the supplied fields into the current single-object/future-object appearance.
Connector routing defaults to orthogonal; a clear aligned route can contain one
straight segment. Programmatic Sticky/Connector creation accepts an optional
Id128, otherwise the JS application layer generates a UUID.

In all three interaction modes, `captureSnapshot` reads the committed document
without local selection or temporary overlays. The host decides whether to allow
export or duplication. Capture leaves history, selection and the outbound queue
unchanged. An active text editor or pointer gesture can block capture. Finish or
cancel the interaction explicitly before taking a checkpoint.

Snapshots require the data owner's `generation`, exact decimal `documentRevision`
and canonical `recoveryFrontier`. The returned bytes and `checkpointDigest` are
owned JS values. Pass the same metadata/digest and a nonzero resource binding to
`createRuntime({documentId, restore:{bytes, metadata}})` in a fresh mount. Resource
bytes are supplied separately through their full current binding tokens. Restore
does not recreate History or the pre-checkpoint applied-operation ledger: replay
only operations after the matching frontier. An `onOperation` byte delivery means
canonical local apply, with no persistence guarantee; remote apply does not echo
through that callback. `onFrame` describes completed GPU work, not physical scanout.

Chrome/WebGL2 is the exercised browser profile. The SDK includes synthetic native
input/composition tests; actual OS IME, physical touch and other browsers still
need device qualification. The known D07 Protobuf/Abseil allocation-failure hang
remains unresolved. These limitations prevent claiming production readiness.

The published `20261031-4fc3ebfe` preview contains the preceding JS SDK. The new
Shell/Axis extensions require a matching rebuilt wrapper/WASM and are not added
to previously published immutable assets. See the checked declarations for the
exact supported API. Unsupported operations reject with `AxiomError`.

Image export (`imageExport: 1`, introduced in `1.0.0-preview.4`; use matching wrapper/WASM versions):

```js
const image = await runtime.exportImage({format: 'png', scale: 2});
// Caller owns image.bytes; Shell chooses filename/storage/download behavior.
const blob = new Blob([image.bytes], {type: image.mimeType});
```

`exportImage()` captures committed visible content, including objects outside the
viewport and negative coordinates. It excludes hidden objects, selection handles,
caret, provisional creation, IME preedit and drag/crop previews, and does not finish
text or change the document, History, selection, camera or outbound queue. Empty
boards use the current viewport. The shared Runtime renders an independent raster
target through the existing Scene/Skia path; it does not capture the live canvas.

Options: `format` is `png` (default), `jpg` or `jpeg` (both JPEG); `scale` is finite
positive pixels per world unit (default 1); `padding` is integer output pixels
0..1024 (default 16); `quality` is 0..1 (default .92, JPEG only). `bounds` optionally
selects world `[left,top,right,bottom]`; otherwise complete visible content bounds
are used. Dimensions round up. Returned `bounds` include padding and rounding;
`generation` is the exact committed generation as a decimal string. Optional
`generation` rejects a stale query with `STALE_TARGET`.

`background` is `document` (default), `transparent` (PNG only), or an opaque RGBA
`Color` for a solid override. `includePattern: false` keeps the document base
color and suppresses its dots, grid, paper grain and ruling.
Transparency excludes all background pixels. Transparent JPEG requests reject.
Object erase masks reveal the selected background, without transparent holes or
black JPEG patches in opaque exports.

The result contains an owned `Uint8Array bytes`, `mimeType` (`image/png` or
`image/jpeg`), `width`, `height`, `bounds`, and `generation`; no heap views, rendering
objects or native owners escape. The query is serialized on the Runtime owner
thread and rejects closed, unavailable, reentrant or conflicting publication calls.
The Windows caller wrapper offers `export_image(options)` over the unchanged JSON
C ABI: `Response.bytes` is caller-owned and `Response.value["value"]` contains the
same metadata. No new DLL exports or internal headers are required.

Dimensions are limited to 8192 per axis and 16,777,216 total pixels, with at most
128 MiB encoded bytes. `EXPORT_TOO_LARGE` rejects before allocating the raster;
reduce scale or request smaller bounds. Missing/failed image or required font
resources reject with `RESOURCE_UNAVAILABLE`; export never saves placeholders.
Invalid options reject without partial bytes, and render/encoding failure
reports `EXPORT_FAILED`. This version performs synchronous raster/encoding work;
large exports can briefly occupy the owner thread. Web verification does not
establish Windows DLL/device qualification.

## Tables

`runtime.table` is the public Table/1 capability. Create an independently stored
leaf object; its cells do not become separate selectable document objects:

```js
const {objectId} = await runtime.table.create({rows: 3, columns: 3, x: 40, y: 40});
const table = runtime.table.read(objectId);
if (table.available) {
  const cell = {objectId, rowId: table.rows[0].id, columnId: table.columns[0].id};
  await runtime.table.edit(cell);
  await runtime.text.replace('Hello');
  await runtime.text.finish();
  await runtime.table.setCellStyle({...cell, fill: [0.9, 0.95, 1, 1], format: {bold: true}});
  await runtime.table.insertRow({objectId, index: 1});
  await runtime.table.setColumnWidth({objectId, columnId: cell.columnId, size: 160});
}
```

Rows/columns have Runtime-allocated stable IDs; indices describe insertion position
only. Cell readback is row-major and contains owned text/style values, not internal
RichText or scene objects. `read()` without an ID reads the single selected table.
Commands accept an optional exact decimal `generation`; an omitted generation is
captured at submission, before entering the command queue. Refresh after stale or
conflicting results. `TABLE_REJECTED` preserves canonical state and History.

`readBuildInfo().features.tableBulkEdit === 1` indicates
`table.setFill({objectId, generation, fill})` and
`table.clearContent({objectId, generation})`. Pass the exact decimal generation
from `table.read()` and finish any active text edit before reading it. The fill
sets all cell colors from one RGBA value. Clearing removes text from every
cell, preserving its size, fill, and initial typing style. Each changed request
publishes one conditional EditTable operation and one undo entry. An unchanged
request succeeds without publication. Both commands resolve with `objectId` and
the resulting decimal `generation`. Operation action IDs 7 (fill) and 8
(clear content) use the existing Table/1 payload and preimage. Older operation
readers reject these action IDs. Table Snapshot encoding is unchanged.

Methods: `create`, `read`, `select`, `edit`, `navigate(1|-1)`, `insertRow`,
`insertColumn`, `removeRow`, `removeColumn`, `setRowHeight`, `setColumnWidth`,
`setCellStyle`, `setGridStyle`. Cell methods use `objectId,rowId,columnId`; axis
methods use `objectId` and the corresponding stable axis ID. Insertion takes
`objectId,index`. Size methods take `size`. Cell styles accept `fill` and `format`
(color, fontSize, font, bold, alignment). Grid style accepts `color,width`.

Limits: 1..64 rows/columns, at most 1024 cells, dimensions 24..16384 world units,
text at most 1 MiB per table; grid width 0..16 and font size 1..512. Cells wrap with
6-unit padding and clip at the stored row height; confirmed text editing grows
that height when necessary. The last row/column cannot be removed.
Select a cell, double-click or press Enter to edit; Tab/Shift+Tab navigates while
not editing. Drag internal row/column boundaries to preview size, release to
commit, or cancel the pointer to discard. IME uses the existing native fact lane.

Table edits, Snapshot restore, Operation transfer, conditional Undo/Redo and
PNG/JPEG export use shared Runtime owners. Version 1 conservatively rejects an
edit or compensation if its captured table content conflicts with remote changes;
it does not promise automatic merging of independent concurrent cell edits.
Table snapshots require `table-v1` capability; unsupported readers reject instead
of dropping table data. Grid paint version 1 is independent of boundary geometry;
future hand-drawn styles require an explicit version/capability extension. They
are not exposed by this version.


## Sketch appearance v1

Check `readBuildInfo().features.sketchStyle`, `patternFill` and `appearancePreview`
(all `1`) before offering these controls. `runtime.appearance` edits Shape
(rectangle/ellipse/triangle), Connector/line/arrow and Sticky plates. With
`features.sketchExtended === 1`, it also edits VectorPath, shared Table grid
roughness and Section document boundaries. Group itself is excluded and never
recursively edits its children. Images, text and freehand strokes keep their
existing owners. Table grid paint remains in `table.setGridStyle`, with explicit
per-parameter eligibility as documented below.

```js
await runtime.appearance.setDefaults({enabled: true, roughness: 1});
const observation = runtime.appearance.read();
await runtime.appearance.patch({fillKind: 'hachure', gap: 8, hatchWidth: 1}, observation);
const {token} = await runtime.appearance.begin();
await runtime.appearance.updatePreview(token, {roughness: 1.75}); // any number in [0,3]
await runtime.appearance.commit(token); // one atomic Operation / History entry
// Alternatively await runtime.appearance.cancel(token).
```

`read()` returns canonical values, per-parameter `mixed` names, eligible/excluded
roots, per-object owned values and a complete opaque `stamp`. Seed differences do
not make roughness mixed. `fillEligible/fillExcluded` separately describe plate
fill applicability, including Connector exclusions. Patches keep unmentioned
fields and each object's seed. The observation argument is captured at call time
when omitted. An explicit old observation rejects after selection, generation,
scene, permission or lifetime changes; it never retargets a different selection.

`begin()` captures exact targets/preimages. Updates accumulate in one local preview
and publish no canonical Operation. `commit()` publishes once; unchanged commits
and cancellation publish nothing. Export and `read()` use committed content during
preview. Do not keep a token after commit/cancel, resize/rebind, selection/document
change or close. Foreign, malformed or stale tokens reject and clear the preview.
SDK calls are owner-thread queued and reuse normal close/reentry/receipt rules.
`applied` is Runtime application, not external persistence or cloud acknowledgement.
Tokens and stamps are instance-scoped owned DTOs; retain every identity component.
All uint64 seed/stamp/serial values use decimal strings, never JS Number.

`enabled:false` keeps an allocated seed; enabling again and changing roughness,
color, opacity or fill reuse it. `roughness:0` keeps the seed and regular outline;
it does not disable pattern fill. `reseed:true` explicitly chooses another stroke,
with normal Undo/Redo. `styleVersion:1` is read-only, distinct from SDK version.
Copying canonical objects preserves appearance. Unsupported versions/readers reject.
Snapshot v3 requires bit128 plus `sketch-style-v1` / `pattern-fill-v1` requirements;
no historical descriptor is rewritten. Operations use the extended closed property
codec; consumers must reject unknown properties rather than discard them.

`fillKind` is `none`, `solid`, `hachure` or `crosshatch`; colors are RGBA `[0,1]`.
Pattern parameters: angle `[-180,180]` degrees, gap `[2,1024]`, hatchWidth `[.1,64]`;
resolved defaults are `-45`, `8`, `1`. Density/width do not track outline width.
On existing plates, pattern parameters require a pattern fill. `strokeWidth` is
`[.01,1024]`, opacity `[0,1]`; `dash:[]` clears dashing, otherwise provide an even
list of at most64 positive lengths. Dashed outlines use one pass. Clearing a
canonical property removes its paint, including any retained shape values.
Enabling a missing paint resolves the regular palette (Sticky's absent plate
remains yellow). Seedless future defaults retain
color/density/width preferences while disabled and do not enter document Undo.

`readDefaults()` and `setDefaults(patch)` address future creation separately.
Runtime reserves a transient seed for creation preview and materializes that same
seed at commit. Preview/committed rendering/export use shared C++ paths, never a
Shell drawing implementation. Generation is bounded:8192 hatch segments,32768
commands,4096 connector segments; over-dense hatching uses a deterministic,
origin-aligned integer stride. Cache budget is64 entries/131072 commands per thread;
paint colors, opacity, transform and camera do not resample paths. See the scoped
[design contract](../../docs/planning/sdk/sketch-v1-design.md) for algorithm identity.

Sticky's first changed appearance patch also materializes its v1 metadata/seed when
`enabled:false`. Explicit None without that record rejects, preventing old codecs
from silently eliding it into a yellow plate. No-op patches do not create metadata.
This is a compatibility requirement of the existing Sticky default, not another
selection or History owner.


### Sketch v1 extended object capability

`readBuildInfo().features.sketchExtended === 1` / shared Session feature `sketchExtended: 1` extends appearance to VectorPath, Table grids and Section document boundaries. `strokeEligible`/`strokeExcluded` and `fillEligible`/`fillExcluded` report per-parameter applicability. Table grid paint remains exclusively in `table.setGridStyle`; generic stroke/fill patches reject when all selected targets are inapplicable. Group is not recursive.

`createVectorPath({commands, fillRule?, x?, y?, objectId?})` returns `{objectId, generation}` after shared owner application; omitted identity is allocated by Runtime. Commands are owned value tuples (`move`/`line`: `point`, `quad`: `control`/`point`, `cubic`: `control1`/`control2`/`point`, `close`), at most 4096, finite coordinates with absolute value ≤1e7, exact two-number points. Fill rule is `nonzero` or `evenodd`. `readVectorPath(objectId?)` returns owned canonical commands, transform, appearance and generation, never a mutable path or private engine handle. Windows caller-side equivalents take/return owned Json through the unchanged C transport ABI.

New paths always retain versioned appearance metadata even with sketch disabled; canonical curve geometry/fill rule are preserved. Open outlines are not implicitly closed. Snapshot reader capability `extended-sketch-v1` uses the additive internal bit 256 (current full profile 511); older profile 255 rejects these object extensions, including disabled metadata. SDK version 0.1.0 and styleVersion 1 are distinct. Preview/patch/error/thread/lifetime rules remain those of the shared appearance owner. This local development verification does not establish Windows DLL ABI qualification.


### Rounded corners / handwriting resources

Appearance values/patches add `cornerRadius` in object-local units [0,16384], independent of roughness. Radius0 clears the canonical property. Rectangle/triangle and Connector support it; `radiusEligible/radiusExcluded` report applicability, with mixed values only across eligible roots. The requested radius is clamped geometrically to prevent overlapping fillets. Existing preview/token/History semantics apply, and creation defaults materialize only on supported object kinds. Connector route/endpoints stay canonical; only its displayed interior bends round within obstacle constraints. New orthogonal connectors start with a local radius of 4. An explicit creation default, including zero, takes precedence. Existing objects retain their saved radius. Snapshot requires `rounded-corners-v1` (bit512).

The demo font picker offers Noto Sans CJK SC and NearHub 手绘. New handwriting
presets prefer the Excalifont variant with Xiaolai when it is ready and use the
variant with Noto otherwise. Each variant records its fallback through a
distinct font resource ID. Excalifont text can be laid out while that resource is
pending when Excalifont covers the text. The external Demo font archive includes its licenses.

The Demo has tools, appearance properties, text/object properties, then board tools. Create/edit/select text to choose the font; the selector is not an implicit mutation of unrelated objects or global settings. Assets keep original upstream names and copyright; UI display labels can be separate. Renaming/modifying a font does not remove its OFL obligations or transfer upstream design ownership. SDK0.1.0 remains an unpublished candidate; Windows DLL ABI requires separate Windows evidence.

Ink v2 adds `setBrushConfig` / `readBrushConfig` on the root facade. Families are
round=1, marker=2, chalk=3, crayon=4, watercolor-lite=5, transient laser=6.
`pressureSource:1` (simulated) is the default regardless of browser pressure;
`pressureSource:2` requires a pressure-capable source and valid pressure on every
sample. Invalid config/unknown fields reject without changing the document.
`roundMode:1|2`, size/opacity/color, markerAngle/markerFlatness, density,
textureScale/deposition/wetEdge and laserFadeMs/laserTailLength are owned values.
Readback returns a copy. Owner-thread queue, error and close semantics are unchanged.
Configuration freezes for each new session; changes affect subsequent sessions.
New persistent profiles save one compact spine plus effective pressure, config,
seed and versioned built-in resource binding. They contain no raw/dab/outline
copies. The internal compact-stroke-v1 reader bit is 2048 (full profile4095).
Old brush records remain readable. Laser creates no Operations or Undo entries and
is excluded from snapshot/export. The Demo provides eight choices across six
families. By default, the independent Skia preview and the committed stroke use
the same captured brush color and opacity.
Use **参数 → 笔迹预览** to choose **跟随正式笔迹** or set a debug color and opacity.
From a consumer, call `await sdk.diagnostics.setInkPreviewColor(null)` to
restore the default, or pass normalized `[r, g, b, a]` for a fixed tint.
`sdk.diagnostics.readInkPreviewColor()` returns the current setting.
The transient laser retains its selected color while fading.

When `sdk.readBuildInfo().features.inkPreviewHold` is 1, the Demo also offers
**正式笔迹上屏后停留**. Read `sdk.diagnostics.readInkPreviewHoldMs()` or call
`await sdk.diagnostics.setInkPreviewHoldMs(500)`. The Web default is 0 ms.
The [per-stroke hold](../../docs/planning/sdk/js-v1-contract.md#skia-preview-hold-after-presentation)
accepts 0–1000 whole milliseconds after presentation of opaque ink.

Persistent compact profiles also support package revision 2. The Demo uses this
revision for smoother midpoint-quadratic centerlines and distinct dry chalk,
directional wax and transparent watercolor materials. Revision 1 stays readable
with its original material. `selectBrush(profileId, 2)` selects the new version;
later `setBrushConfig()` edits preserve that preset's internal evaluator/resource
binding. No expanded dab/outline is stored. The Web and React Native demos share
the same brush controls. Open **颜色与线宽 → 全部笔刷参数** for the active
brush. These settings apply to the next stroke.

| Brush | Parameters in the demo |
| --- | --- |
| All eight brushes | RGB, color Alpha, whole-stroke opacity, and width |
| Pen | Fixed-width or pressure-sensitive round tip |
| Pressure-sensitive Pen, Marker, Fountain Pen, Pencil | Pressure source, thinning, min/max width ratios, streamline, smoothing, easing, start/end taper and cap |
| Marker | Nib angle in degrees and short-to-long axis ratio |
| Chalk, Crayon, Watercolor | Pressure source, thinning, min/max width ratios, streamline, easing, start/end taper and cap, and paper texture scale |
| Chalk / Crayon / Watercolor | Chalk coverage / wax deposition / watercolor wet edge, respectively |
| Laser | Maximum trail length and fade duration |

The simulated pressure algorithm is adjustable for pressure-sensitive presets that
derive width from travel samples. Fountain Pen uses its directional width profile.
The precise inputs accept the SDK ranges for taper and texture scale. Editing a
min/max width ratio activates config v3 for the next stroke on a compatible preset.

### Shared round/marker tuning

`setBrushConfig` accepts owned numeric/boolean controls `thinning` [-1,1],
`streamline`/`smoothing` [0,1], `easing` (1 linear, 2 ease-in, 3 ease-out,
4 smoothstep), `pressureModel` (1 timed speed, 2 distance proxy),
`startTaper`/`endTaper` [0,4096] world units, and `startCap`/`endCap`.
Round and marker revisions 3/4 select config v2; changing these controls on an old
round/marker preset explicitly promotes subsequent sessions. Legacy chalk/watercolor and laser reject non-default vector tuning;
crayon/chalk/watercolor revision 3 admit their documented subset. Config version is a compatibility discriminator, not
a consumer-chosen engine/resource binding. Unsupported versions reject.

Controls freeze at session begin and affect the next session. Existing owner-thread
command receipts and lifetime rules apply; admission is not presentation or durability.
`readBrushConfig` returns copied values, including the supported tuning defaults for
legacy presets. The Windows JSON control transport uses the same fields, validation
and receipts without adding DLL exports or exposing C++ Runtime state.

Revision 4 uses PF-style bounded startup pressure initialization, distance pressure
recurrence, and default zero taper with round caps. Streamline normalizes the
centerline; smoothing filters paired outline anchors, then joins their midpoints
with quadratic curves. Revision 3 retains its previous centerline-fitting behavior.
These are explicit incremental adaptations, not all-input PF pixel parity.
Pressure-to-width easing is separate from pressure generation and whole-stroke opacity.
Taper applies to world arc length and cap flags affect untapered endpoints.
Replay uses persisted effective knots and config, never pressure simulation again.
Historical config v1 bytes/interpretation remain unchanged; older readers reject v2.

A new session starts with `round-handdrawn` revision 7. This
preset uses the revision 4 evaluator with NearHub blue `#0A3EDB`, size 4, opacity 1,
distance-based simulated pressure, linear easing, zero thinning and smoothing of 0.5,
streamline 0, zero taper, and round caps. The Demo offers widths 4, 8, 12, 16, and 20
in the brush toolbar. The parameter panel accepts precise values.

The eraser starts in whole-object mode. Choosing the partial eraser
changes the session's selection. Explicitly selecting a previous brush
revision retains its original defaults.

The Demo's Pencil uses `selectBrush('pencil-compact-v1', 4)`. It uses a built-in
seeded graphite material. Pressure affects both width and pigment coverage, and
fine grains soften the edge within the nib footprint. Its defaults are size 12,
`thinning: 1`, `minWidthRatio: 0.1`, `maxWidthRatio: 1`, and timed-speed simulated
pressure. This model keeps simulated pressure at or above 0.2 during fast input.
The Demo offers widths 12, 16, 20, 24, and 28. The parameter panel exposes both
ratios. Revision 2 uses the same graphite material with distance-based simulated
pressure. Revision 1 has a solid appearance. Operations and Snapshots with
graphite strokes require a reader with the graphite material.

Brush config `version: 3` opts into width ratios. Supply two finite values with
`0 <= minWidthRatio <= 1` and `minWidthRatio <= maxWidthRatio <= 3`. Each ratio
is relative to `size`. A zero maximum requires a zero minimum and yields no visible mark.
The Demo lowers the minimum when the maximum moves below it. Easing shapes the pressure response within the range.
Taper is applied afterward and can narrow the tip further. Edits use the same
`setBrushConfig` and `readBrushConfig` calls. The values affect new strokes and
are stored in their Operations and Snapshots. Readers without config v3 reject
these strokes. Earlier config v3 readers also reject maxima above 1 or equal to 0.
Existing strokes use their original width rule.

The Demo uses `selectBrush('highlighter-compact-v1', 1)` for the yellow Marker.
Its defaults are color `#FFEB3B`, opacity 0.45, size 24, a 45° nib angle,
and a 0.6 ratio of short to long nib axes. It uses distance-based simulated
pressure with linear easing, thinning and streamline 0, smoothing 0.5, zero
taper, and flat ends. The Demo offers widths 12, 18, 24, 32, and 40.
The parameter panel displays the angle in degrees. The SDK's `markerAngle`
uses radians, so 45° is `Math.PI / 4`.

The Demo uses `selectBrush('fountain-pen-v1', 10)` for the fountain pen, with
default color `#000000` and width 4. The Demo offers widths 2, 4, 8, 12, and 16.
At its default settings, downstrokes are heavier than upstrokes and horizontal
strokes use the nominal width. At the top of a reversal, the heavier
downstroke covers the end of the thin upstroke and reaches full width below
the turn. At tight upper reversals, the join follows the widening edge of the
downstroke. The compact stroke stores the fitted centerline and effective
pressure. Revision 9 simplifies dense fitted samples before deriving the
outline, reducing visible burrs at tight turns. Revisions 8 and 9 use compact
signal version 5 in Operations and Snapshots. Earlier strokes replay with
their original geometry rules. The simulated pressure algorithm selector is
omitted for this preset because the width follows stroke direction. Device
pressure can add variation to the directional effect.

### Pressure crayon

The Demo selects `selectBrush('crayon-wax-v1', 8)`. It defaults to red
(`#E03131`) and size 18, with width shortcuts 12, 18, 24, 32, and 40.
It renders mottled wax with paper gaps across the body, irregular
flanks, and directional rub marks that fade at the start and end. The compact
carrier stores the centerline, effective pressure, seed, and built-in material
binding. Revisions 7 and 8 use material 9. Revision 7 defaults to size 16.
Pressure controls both width and pigment/texture contact. `deposition` controls
wax coverage and `textureScale` paper scale. Existing width/opacity, thinning,
streamline, easing, pressure model, taper and cap fields use the same owned control
transport and session-begin capture. There is no per-dab or image API/persistence.
Preview, canonical, image export and replay share the same Skia helper.

The Demo selects `selectBrush('laser-transient', 3)`. Its defaults are
`#FF1B0C`, opacity 0.75, head width 16 board units, maximum trail length
4000 board units, and fade duration 4000 ms. The trail narrows toward the tail.
Parameter changes apply to the next trail.


### Chalk and watercolor

`selectBrush("chalk-compact-v1", 6)` defaults to green (`#2F9E44`) and size 12, with
irregular flanks and faint seeded dust grains. Chalk exposes `density` and
`textureScale`.

`selectBrush("watercolor-lite-v1", 4)` defaults to light blue (`#73B9EF`),
size 40 and opacity 0.8. Pressure varies pigment concentration and the default
`thinning: 0` keeps wash width steady. `wetEdge` adjusts the wet rim and
`textureScale` adjusts the paper grain and broad pigment variation. When a
stroke doubles back, local changes in direction add bounded pigment buildup.
Subdividing a straight pass at constant pressure preserves its coverage.

Both presets use the existing config v2 controls for simulated or device
pressure, thinning, streamline, easing, pressure model, taper and caps.
Smoothing is fixed at 0.5. Watercolor revision 4 strokes require a reader
that supports material 10. Historical revisions replay with their original
materials. Both store compact knots, seed, and the material binding, with
one whole-stroke opacity application. Separate strokes compose with SrcOver.


Live partial erasing uses transient per-stroke masks and the existing Skia full-scene
replacement presenter. Preview and commit share the same object-local swept mask;
non-ink objects and colored backgrounds remain visible through the cutout. Sparse
pointer samples are joined geometrically. Canonical state/History/publication change
only on Up. Unsupported opaque-coverage hit geometry for textured material strokes
uses conservative bounded candidates; the renderer still clips against actual ink.


Version readback: `readBuildInfo()` reports `sdkVersion` (`X.Y.Z.Build`),
`sdkSemver` (`X.Y.Z`) and numeric `buildNumber`. npm `version` stays X.Y.Z with
separate buildNumber metadata. Local builds use Build=0; release artifacts share
one pipeline build number. See sdk/VERSIONING.md.

Private CPU compute assets are shipped under `internal/cpu-worker-*` with a matching build identity. They contain the shared C++ exact-path kernel compiled as an isolated, CPU-only WASM module. Current root editing remains synchronous; these assets do not activate pending Up or change commit/presentation semantics. Consumers continue importing the package root. Partial results are never document data.


Private CW2 development profile: `AXIOM_CPU_PENDING_ERASE` defaults OFF. The
controlled candidate build connects partial-erase DOM Up to the existing Runtime
pending owner and same-build CPU Worker; readState and operation events remain
committed-state facts. Candidate pending erase admits subsequent erasing and
viewport navigation; competing canonical mutations explicitly reject Busy until
that queue drains. This is an intermediate controlled profile, not general
mixed-editing activation. Worker construction uses the already charged fixed
64 MiB heap; the resident8 MiB path cache and normal public exports remain
unchanged. No private Worker/pending modules are consumer business APIs.


0.5.0 release profile: published Web SDK/Demo builds explicitly enable
AXIOM_CPU_PENDING_ERASE. The preceding OFF/CW2 paragraphs describe development
checkpoints. The existing Runtime admits ordered pending erase/create/transform/
History work while the same-build isolated CPU Worker computes exact paths.
The controlled erase domain remains algorithm-v4 compact round/marker with
translation/rotation/uniform scale; unsupported document brush mixes use the
existing legacy path. One fixed 64 MiB Worker and at most eight intents remain.
Pending state is a read-only DTO; mutation promises resolve at terminal Runtime
commit/failure, never at admission. While such a promise is pending, the Web owner
can also pump its queue on a timer if animation frames stop; this is not a
presentation or durability acknowledgement, and a browser may suspend all
execution for a frozen page. Worker tail latency and physical-platform
qualification remain open. Native package build profiles do not enable this Web
executor. All assets must come from the same installed package.

An ordered local intent that fails after admission rejects its promise and reports
CPU_PENDING_FAILED via onError. For example, publication capacity denial returns
a terminal LOCAL_INTENT_FAILED event without advancing canonical generation.

0.5.1 retains the enabled Web Worker release profile and integrates erase/navigation
correctness and rendering reuse improvements. The settled-navigation diagnostic
checkpoint remains BLOCKED / ROOT_CAUSE_NOT_ESTABLISHED; original EFF4 performance
acceptance remains unmet. Private timing/progress observers remain off in releases.

0.5.2 fixes Android NDK aggregate initialization in the shared navigation path and
keeps the 0.5.1 runtime behavior and enabled Web Worker release profile.

### Explicit live board commands (W0 0.1.0)

The Web root exports `createWebCommandClient()` for hosts that already own
Controllers and board grants. The client is in-process; no CLI, MCP server or
network connection is needed. It holds routes, not documents or permissions.
For example:

```js
import {createWebCommandClient} from '@mostorm/axiom';
const commands = createWebCommandClient();
const target = {sessionId: 'host-session', canvasId: 'board-id', connectionId: 'fresh-route-id'};
// These values come from the host, not from an untrusted display name.
const unregister = commands.register({target, controller,
  authorize: (permission, selected) => hostPolicy.allows(selected, permission)});
const caps = await commands.capabilities(target);
const read = await commands.execute({command:'live_read', target});
if (caps.permissions.write && caps.methods.includes('scene.patch')) {
  const result = await commands.batch({target, basis:read.basis, changes});
  // Inspect result.status, results, failed, remainingFrom and each commit.
}
const png = await commands.execute({command:'live_screenshot', target});
// png.bytes is an owned Uint8Array; the host decides where to save it.
unregister();
```

`execute` also accepts `live_import`, `live_patch`, and `live_patch_atomic`;
`batch` is the typed convenience form of a patch, with optional `atomic:true`.
Scene export is `live_read`. The SDK's Scene JSON subset and incremental versus
atomic semantics are defined in `api/scene-json.md`. Atomic mode
never falls back to incremental. Capabilities report exact methods supported by
the supplied controller and its build, and current host read/write permission;
queries and dispatches recheck the synchronous, non-reentrant `authorize`
callback. Callback exceptions deny access. The host must use authenticated
identity and maintain the actual grants; a target or its display name is not
an authorization. Each new route for the same session and canvas supersedes
its previous connection. Calling the returned unregister function fences new
calls, but cannot recall a call already dispatched to the Controller.

Every call specifies the complete target. Only one call can be in flight per
route; concurrent calls reject with `LIVE_BUSY_NOT_DISPATCHED`. A successful
`live_read` supplies the complete opaque basis required by the next write.
Each dispatched write consumes that read even if it fails; read again before
another write. A thrown write is conservatively `LIVE_WRITE_OUTCOME_UNKNOWN`;
never replay it automatically. Read and reconcile the actual state first, and
remember that a read does not prove an older operation has stopped. Incremental
results may contain a committed prefix and a failed or unknown item. A draft
revision from the C1 file tools is not a Live basis. Commit receipts establish
Runtime application only, not presentation, file saving or cloud durability.
All request values are copied at invocation; returned DTOs and PNG bytes are
owned by the caller. Calls run on the Web owner thread and follow the Controller's
close and non-reentrancy rules. See `verification/web-commands/RESULTS.md` for
compatibility and evidence; W0 remains an integration candidate.

## Session navigation

### Temporary viewport overlays

Create explicit layers with `runtime.overlays.createLayer()`. Each layer accepts
`set({type:'cursor', id, color, position, label?})`, `set({type:'highlight', id,
color, ids, label?})`, and `set({type:'bounds', id, color, bounds, label?})`.
Coordinates are world coordinates; colors are `#RRGGBB` and labels are plain text.
Highlights follow the indexed root IDs as the scene changes. Rectangles, ellipses,
triangles, diamonds and parallelograms use their shape edges, including object and
parent transforms. Vector paths, supported strokes and connectors use the native
visible geometry, and a group uses its descendants' contours. Text, images and tables
use the same local visual boundary as native selection. Objects without an available
exact contour fall back individually to their world bounds. Fallback includes erased
or sketch-styled basic shapes, unsupported stroke formats, geometry operations that
cannot be resolved, compact or legacy strokes above 512 knots or samples, vector
paths or brush outlines above 8,192 commands or points, dab strokes above 512 dabs,
and more than 256 erase masks. For compact ink, exact outlines currently cover
round algorithm versions 1 and 2 and round/marker version 4; other versions fall
back. Missing or hidden objects
are skipped until visible. Zero-width or zero-height bounds are accepted. Marks do
not participate in hit testing or document operations.

Highlights of the same object in different marks or layers use separate screen-space
outline bands. Labels wrap to at most three lines and are shortened with an ellipsis
when necessary. Their placement avoids other labels and cursor tips and stays inside
the viewport. If no non-overlapping position is available, the label is omitted for
that frame; the mark itself remains visible.

`set` replaces the whole mark with that ID in its layer, including across types.
Input is copied; invalid input leaves the previous mark intact. `remove(id)`, `clear()`
and `setVisible(boolean)` affect only their layer. A hidden layer still accepts updates.
They return `{status:'accepted'}`, `{status:'invalid', reason}` or `{status:'inactive'}`;
accepted means queued for presentation, not presented. `dispose()` is idempotent and
old handles return inactive after disposal or Runtime close. A Runtime supports 64
layers, 1,024 marks per layer, 256 object IDs per highlight, 256 UTF-8 bytes per mark
ID and 4,096 UTF-8 bytes per label; exceeding a limit returns invalid, while layer
creation over the limit throws `AxiomError('CAPACITY')`. Calls run on the owner thread.
The `overlay.html` page in the Web demo package is an offline example.

```js
await runtime.setCanvasBounds({width: 800});
await runtime.setPanConstraint({horizontal: false, vertical: true});
```

Both axes default to enabled. Pass both as true to unlock, and use
`setCanvasBounds({})` to remove navigation limits. See the
[navigation contract](../../docs/planning/sdk/viewport-navigation.md).


## Touch policy

Each Runtime starts with `unified` pen/finger input and `off` palm handling.
Applications can configure new contacts without changing the selected tool:

```js
await runtime.setTouchPolicy({
  penFingerMode: 'separated',
  palmMode: 'smartEraser',
  stylusThreshold: {width: 4, height: 4},
  palmThreshold: {width: 24, height: 16},
  palmEraser: {mode: 'followTool', size: 80, minMoveDistance: 12, disableWhenWritingCount: 2},
});
const policy = runtime.getTouchPolicy();
await runtime.resetTouchPolicy();
```

With the ink tool active, `smartEraser` uses `palmEraser.mode` to decide what
to erase. The initial and reset value `'followTool'` reads the ordinary eraser
preference at each new palm contact. For example, select `'objectEraser'` and
then `'ink'` to erase whole strokes on the next sweep. Select `'partialEraser'`
and return to ink to erase only the swept area. To pin the behavior independently:

```js
await runtime.setTouchPolicy({palmMode: 'smartEraser', palmEraser: {mode: 'partial'}});
await runtime.setTouchPolicy({palmEraser: {mode: 'object'}});
await runtime.setTouchPolicy({palmEraser: {mode: 'followTool'}});
```

Both modes target writable ink present at contact start. The palm size stays
independent of the tool diameter. Changes leave active and queued sweeps and
the ordinary eraser settings unchanged. Older clients that relied on always
clipping ink should explicitly request `'partial'`.

The setter accepts partial nested updates and returns the complete applied value.
Thresholds, eraser size and movement are screen logical pixels (CSS pixels on
Web), independent of camera zoom. These initial values need device calibration;
they are not physical dimensions. Each contact retains the configuration it
started with. A system pen takes precedence. A touch is a passive pen only when
both valid contact dimensions are strictly below the stylus thresholds. Web
Pointer Events cannot distinguish a measured dimension of exactly 1 from its
specified fallback, so either such dimension is treated as unavailable. When
geometry is unavailable no palm erase is inferred.

In edit mode with `separated` and the ink tool active, an ordinary finger tap
selects the hit object, including a Sticky text area; a blank tap clears the
selection. A later finger tap on an already-selected editable text, Shape, or
Sticky opens its existing text editor; two quick taps select and then edit.
Finishing that editor keeps the ink tool active. A drag that starts on an already-selected writable object moves the
selection. A drag starting elsewhere pans the canvas and keeps the selection.
The tap tolerance is four screen logical pixels, independent of zoom. A second
finger takes over navigation and cancels an unfinished object move. Pens still
write over objects. This does not change the active tool or its brush settings.

`reject` ignores palm contacts. `smartEraser` needs stable large-contact samples
and movement before erasing committed, writable ink. It stops for the remainder
of the palm contact when a second local writer starts; the palm must lift and
touch again to resume. When one writer is active, a measured thin second touch
stops the palm on Down while its classification stabilizes. If later samples
resolve to a different kind, that conservative stop still requires a new palm
contact. `off` treats large contacts as ordinary fingers. These
Smart erasing requires an explicit `localSingleUser` permission context; an
unconfigured or unavailable context ignores the palm. Permission or object-lock
changes cancel an in-progress or queued palm erase. These settings do not grant
edit access or change object locks, and are not part of the document or
collaboration protocol. Queries return owned values; setters run on
the Runtime owner queue and reject invalid values. The Windows C ABI uses
`axiom_call` with the `touchPolicy` command; the shared native Controller uses
the same semantics.

For an interactive sample, copy `demos/web/touch-policy.html` into an assembled
Web Demo directory next to its matching `axiom.mjs`, WASM and resources, then
serve that directory using the normal HTTPS Demo server.
