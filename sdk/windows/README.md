# Axiom Windows consumer SDK

### NearHub legacy page import

The candidate C ABI exposes `axiom_import_legacy_json` and `axiom_legacy_action`
in `<axiom/api.h>`; `<axiom/axiom.hpp>` wraps it with
`Runtime::importLegacyJson`. Supply one host-decoded UTF-8 page to `ONCE`, or
use `BEGIN`, ordered complete-envelope `APPEND`, `FINISH` and `PROGRESS`.
Poll `readyForInput` for backpressure and inspect JSON results, not only the
transport status. Use the normal UI message pump; `CANCEL` invalidates staging.
Snapshot persistence and legacy SQLite/MessagePack decoding remain host work.
Windows runtime qualification is still required for this candidate.

Versioning uses `x.y.z`: `z` for small improvements and fixes; `y` for small feature
iterations (reset `z`); `x` for large feature iterations (reset `y` and `z`). A
release with multiple change levels uses the highest one. API/ABI and data-format
compatibility are declared separately in the contracts and release notes.


Windows x64. `axiom.dll` privately links the locked Runtime, Semantic and Skia
implementations. Apps link only the small `axiom.lib` import stub. Headers and
helper JSON code compile inside the application's own CRT; the DLL uses /MT.
No Semantic/Skia CMake package or component archive is needed by consumers.
`Runtime::tableTool()` and `Runtime::sectionTool()` arm the shared pointer creation
presets through the existing Session command boundary. Table creation starts at
2×2; Section supports click/default and drag/custom sizes. Ordinary byte image
import uses the current viewport center. Table text can grow its row using one
local History entry. These additions do not add DLL exports or expose Runtime
objects; actual Windows ABI and native input qualification remain platform checks.
Point selection also supports single-click text entry on an already selected
Shape, RichText, Sticky or Table cell. The shared Runtime opens editing on
release, preserving drags, handles, Group scope and navigation. This behavior
uses existing native pointer input and does not introduce a consumer API.
The shared `textSnapshot()` readback includes `hasText`. It describes the active
editor projection or the selected Shape label when the editor is closed.
Mouse movement also feeds shared creation hover previews for Shape, Sticky,
Table and selected attachment points. Mouse leave/focus loss clears presentation.
Default click sizes and derived styles share the Runtime creation factories.
This source change has not been qualified as Windows ABI/native-message evidence
on the macOS development host.
The shipped demo and example default to /MT and need no VC redistributable;
`-DAXIOM_EXAMPLE_CRT=MD` independently exercises a /MD caller against the same DLL.

Extract `axiom-sdk-windows.zip` and the matching `axiom-demo-windows.zip` to
sibling directories named `sdk` and `demo`. The Demo includes the consumer source
under `example/`. From the SDK directory in an x64 MSVC developer shell, run the following commands.

```powershell
cmake -S ../demo/example -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DAxiomSDK_DIR="$PWD/lib/cmake/AxiomSDK"
cmake --build build
Copy-Item ../demo/share build -Recurse -Force
./build/axiom_example.exe --test
./build/axiom_example.exe
```

`Axiom::SDK` is an imported DLL target. `axiom_deploy(your_app)` copies
the DLL and its ICU data next to the executable. Noto Sans Latin Regular
and Excalifont Regular are embedded. New text uses Noto Sans Latin until
you choose a different creation default.

For managed fonts, extract the matching `axiom-font-assets.zip` so that
`fonts/` is under the DLL asset root. By default that root is `share/axiom/`
beside the DLL. `Options.assetRoot` changes the SDK root and
`FontLoadOptions.assetBase` can override it for a font load.

```cpp
const auto choices = runtime.listFonts();
axiom::FontLoadOptions fontOptions;
fontOptions.onProgress = [](const axiom::FontLoadProgress& event) {
    updateFontProgress(event);
};
const auto selected = runtime.loadFont("noto-sans-cjk-sc", fontOptions);
// After snapshot restore and replay:
const auto recovered = runtime.loadFonts(fontOptions);
```

These methods run synchronously on the creating thread. Callbacks receive
decoded file progress and a binding event. Read `fontId` from the result and
apply it using `setTextCreationDefaults` or `textFormat`. The restore overload
reports failures per ID and preserves the original references in 1.6.0
snapshots, 1.6.0 replay-only drafts and 2.x documents. Managed binds leave
the manifest, Undo and current formatting unchanged.

For custom TTF or OTF files, keep using `runtime.importFont(bytes, fallbackId)`
or the optional-fallback `text/importFont` C command. The DLL also supports
the [native font transport commands](../native/host_contract.md#managed-fonts)
using its existing C/POD ABI.

```cpp
#include <axiom/axiom.hpp>
axiom::Runtime runtime({parentHwnd}); // owns a child canvas HWND, same UI thread
runtime.rectangle();
runtime.permission(1); // explicit local-single-user permission policy
// After the user selects two or more objects: runtime.group().
runtime.frame();       // service in the normal message loop
```

The parent app owns its message loop, layout, storage and network. Native canvas
messages are collected by the DLL using the existing Win32/IMM32 adapters.
Resize via `runtime.resize(logicalWidth, logicalHeight, dpiScale)` on parent resize.
Double-click and native IME share the same Runtime text session as public commands.
Format controls complete composition and retain editing; ordinary commands finish
editing. A BUSY result means pump real messages/frames and retry, not success.

### Windows Ink on a child canvas

The SDK automatically tries Windows Ink on ordinary child canvases and
transparent annotations. An embedded board can pass just `documentId` in
`axiom_options.open_json`. For a screen annotation, pass just
`{"windowsAnnotationOverlay":true}`. The SDK supplies these defaults on
both paths and on RNW.

```json
{
  "enabled": true,
  "brushMode": "round",
  "color": "brush",
  "opacity": "brush",
  "showDelayMs": 0,
  "hideAfter": "presented",
  "hideDelayMs": 0
}
```

Only `round-regular` and `round-handdrawn` use the overlay by default.
Preview paint follows the brush color, effective opacity and scaled width.
Set `"windowsInkPreview":{"enabled":false}` at startup to use ordinary
input while retaining the ability to re-enable acceleration on this session.
`version.features.windowsBoardInkPreview` is `1` for an initialized board
presenter and `0` when initialization failed. Read `windowsInkPreview` for
the enabled state and settings.

While a round-tip pen preset is active, InkDesktopHost collects pen, mouse,
and touch samples. The independent input callback queues measured samples
for the native owner and sends a separate preview copy to InkDesktopHost.
Axiom arbitrates touch drawing and pinch gestures. Child canvases hosted by
WPF, Win32 and RNW share a Direct2D round-tip preview. The host groups
pending moves by contact at the desktop refresh cadence. Press, confirmed
touch, lift and cancellation request immediate work. The pointer callback
does not wait for DirectComposition.
Only its moving tip can briefly extend beyond the latest measured point.
It retracts on a sharp turn, pause, release or cancellation. Axiom receives
only measured samples, including while the host thread is busy.

The legacy `windowsBoardInkPreview: true` now also follows brush paint.
To reproduce the former blue preview, set
`"windowsInkPreview":{"color":"#006eff","opacity":0.5}` explicitly.

Multiple active contacts have independent previews. On release Axiom commits
the stroke through the normal Operation channel. Windows Ink holds the completed
preview until Axiom submits a canonical frame containing the stroke and Windows
composes that frame. The compositor wait runs off both input threads.
Set `windowsInkReleaseHoldMs` in `axiom_options.open_json` to keep each released
preview for the specified number of milliseconds after composition. It accepts
integers from 0 to 1000 and defaults to 0. The next stroke can draw during the
hold. An explicit edit can end the hold once composition is ready.
Cancellation clears the active preview. While InkDesktopHost
owns an active contact, brush changes and controlled close can return `AXIOM_BUSY`.
The feature uses the existing ABI v1 layout.

If a UI thread repeatedly opens and closes boards, call
`axiom_windows_ink_begin(&scope)` once before opening the first board.
Declare `axiom_windows_ink_scope scope = 0`. After all boards close, call
`axiom_windows_ink_end(scope)` on that thread before unloading the DLL.
Check both return codes. A busy end leaves the scope active for retry.
The scope can retain one detached input and drawing backend for each host
mode. This bounds the Windows 11 input and graphics driver handles left by
repeated presenter destruction. Individual documents, callbacks, windows
and strokes remain session-local. Older DLLs lack these optional exports.
See the [thread and token rules](../../docs/planning/sdk/windows-consumer-v1.md).

Both host modes accept `windowsInkPreview` in `open_json` and subsequent
partial updates. The older host switches `windowsBoardInkPreview: false`
and `windowsAnnotationInkPresenter: false` exclude their respective
presenter and command entirely. Do not combine them with a settings object
for the same host.

```cpp
axiom::Options options;
options.parentWindow = parentHwnd;
options.open = {{"documentId", "0102030405060708090a0b0c0d0e0f10"}};
axiom::Runtime canvas(std::move(options));
auto settings = canvas.readWindowsInkPreview().at("settings");
```

For calibration, `canvas.configureWindowsInkPreview(patch)` can override
brush eligibility, color, opacity and timing. The SDK preserves omitted
fields, including any overrides already applied in this session.

Use `enabled` to switch between Windows Ink and regular input. Use `round` for
the round presets or `allInk` for simplified previews of all persistent writing
brushes. The laser and eraser remain separate. Set `color` to `brush` or
`#RRGGBB`, and `opacity` to `brush` or 0–1. Both delays are 0–1000 integer
milliseconds. The hide delay counts from lift or from composition of the
matching frame (`presented`). Overlapping contacts share a visible layer.
For accelerated round presets, `roundComposition` selects the temporary
stroke renderer. Use `direct2d` (default) or `inkPresenter` (system wet ink).
Check for this field in the settings readback before switching on an older
SDK. Wait for any previous handoff to finish before changing modes.

On a live board `roundSkiaPreview` defaults to true. Set it to false to skip
the regular brush preview for round presets routed through Windows Ink.
This preference survives toggling acceleration. Other brushes and ordinary
pointer input retain their regular preview. Completed-stroke annotation
already uses its own preview. The command still accepts only idle changes.

The C ABI accepts `{"command":"windowsInkPreview","action":"read"}` and
`{"command":"windowsInkPreview","action":"configure","settings":{"enabled":false}}`.
Inspect `value.status` and `value.settings` on success. A `BUSY` response
requires waiting for the current input or handoff to finish.

### Availability notifications

After 2.2.0.123, check `version.features.windowsInkPreviewEvents == 1`
on the ordinary or annotation DLL host. Subscribe on the window owner thread
using the existing ABI v1 entry points.

```cpp
auto watch = canvas.subscribe(AXIOM_EVENT_INK_PREVIEW,
    [&](uint32_t, const axiom::Json& value, std::span<const uint8_t>) {
        ready = value.at("status") == "ready";
    });
canvas.dispatchEvents();
// When unbinding the UI
canvas.unsubscribe(watch);
```

The C mask is 4. C and WPF hosts call `axiom_dispatch_events` on the owner
thread even when no stroke is being drawn. Keep the delegate alive until
unsubscribe or close. Copy the borrowed UTF-8 JSON during the callback, then
post UI work. Never reenter the SDK. The initial and changed values match
`readWindowsInkPreview()` with no binary payload. `reason` is
`presenterUnavailable` on fallback and null otherwise. `recoveryCount` counts
successful returns from presenter retry, even when dispatch coalesces a
brief outage. Ordinary input, disabled settings and normal initial creation
do not increment the count. An initialized host still checks brush eligibility.

### Transparent annotation surfaces

Pass `{"windowsAnnotationOverlay":true}` in `axiom_options.open_json` to open a
transparent DirectComposition canvas. In this mode `parent_window` is a top-level
owner HWND on the runtime thread. Its client bounds set the initial screen bounds.
`axiom_window` returns a borrowed, initially hidden popup HWND. The host places and
shows it, manages its z-order and pumps messages. The SDK destroys it on close.
Transparent pixels still receive input. The document and SDK image-export
background retain their own settings. Omit the option or pass `false` to attach
an ordinary child window.

For an overlay, the Windows DPI at open establishes the mapping from client
pixels to logical canvas coordinates for the session. Changing the system DPI
keeps ink at the same client pixel positions. Resize the borrowed window to the
new physical client bounds when the display changes. An explicit `resize`
request derives physical dimensions from `width`, `height`, and `dpr` and
retains the session's coordinate mapping.
The overlay uses a fixed camera and forwards touch to the active annotation
tool. Wheel input leaves the view fixed. The `pan`, `zoom` and `fit` controls
and the pan tool return `UNSUPPORTED` in this mode.

Check `version.features.windowsAnnotationOverlay == 1` on the opened session.
On that session `{"command":"control","kind":"clearCanvas"}` removes all
document objects in a single undoable edit. An empty canvas succeeds without a
history entry. Check the control receipt for the result. `AXIOM_BUSY` means an
active contact must finish before retrying. The option and command use ABI v1.
See [Axiom Windows screen annotation](../../apps/windows_annotation/README.md) for
the C# WPF consumer and its external SDK test.

Annotations automatically use Windows Ink for round pens. The optional
comparison trail `windowsAnnotationNativeInk:true` selects the delegated
path instead and conflicts with an explicit `windowsAnnotationInkPresenter:true`.
For the standard overlay, `version.features.windowsAnnotationInkPresenter` is `1` when the host
initializes and `0` when the session uses the Axiom fallback. Marker, laser,
eraser and other tools use Axiom input. InkPresenter reserves touch for drawing while it
owns the brush preview.

The native host uses the same round-tip preview as the child canvas, with
the selected brush color and opacity. On release it copies the completed
stroke's measured points to the SDK owner thread. The Runtime applies it
through the ordinary brush and History path. The native stroke stays visible
until Windows composes the committed frame and the optional `windowsInkReleaseHoldMs`
has elapsed. This uses the same handoff as the child canvas. While an InkPresenter stroke is
active, editing controls and controlled close can return `AXIOM_BUSY`. ABI v1
handle, buffer, HWND and thread rules still apply.

Set `"windowsAnnotationInkPresenterClearOnRelease":true` to display the
selected brush color and opacity through release. The InkDesktopHost clears
the live visual on release and delivers the collected points for the Axiom
commit. This option requires the annotation presenter.

For latency observation, add `"windowsAnnotationInkPresenterBluePreview":true`.
This option requires the annotation presenter.
Windows Ink draws the live contact in translucent blue and clears it on release
on the native Ink thread. Axiom renders the committed stroke in the selected
brush and color.

Add `"windowsAnnotationNativeInk":true` to the same startup object to enable
the annotation comparison layer. The option takes a Boolean and requires
`windowsAnnotationOverlay:true` when enabled. For an opted-in session,
`version.features.windowsAnnotationNativeInk` reports `1` after DirectComposition
creates the delegated trail for the canvas and `0` when it is unavailable.
The Windows message collector feeds the wider, translucent blue trail with
confirmed points from pen and mouse input, plus touch contacts that Runtime
has classified as ink, before Axiom builds its next preview frame. The
compositor keeps the recent points visible until the committed stroke takes
over or the input is cancelled.
Axiom owns brush geometry, hit testing, history and document changes.

Controls cover tools/two erasers, presets/ink, selection/appearance/order, camera,
Undo/Redo, Group/Section, RichText/fonts, Image/replace/Crop, Connector/Sticky,
multi-property projection/writes, snapshots, remote operation application and
resource tokens/receipts/publication. Named C++ methods use the same v1 command
vocabulary as JS. Advanced `invoke(command, args, bytes)` is explicitly decoded;
it is not arbitrary canonical patching. Id128 is 32 lowercase hex characters;
uint64 JSON values are decimal strings. See `axiom.hpp` and the shipped example.

For Product Shell / Axis integration, use `subscribe`, `unsubscribe` and
`dispatchEvents` (also serviced by `frame`). Operation subscription attaches a
bounded volatile custody queue. Read retained packets with `nextOperation`, copy
their exact IDs/bytes into the data owner's queue, then `releaseOperations` through
the accepted prefix. `reportOperationStatus` returns actual external durability /
sync facts through the existing Runtime status projection. Listener success is
not custody release or a saved file. A full publication queue rejects local writes;
controlled close stays BUSY until it is drained. `resourceManifest` and
`readResourceBytes` expose current metadata and validated bytes without Semantic
headers. `applyRemoteBatch` returns independent per-packet results, without local
echo or cross-operation atomicity. See the repository's
`docs/planning/sdk/shell-axis-integration.md` for the complete lifecycle and examples.

`api.h` is the C/POD boundary for LoadLibrary and other language bindings.
Check `axiom_abi_version`, size/version of config, and every transport status;
then inspect JSON `ok/code` and actual command receipts. Release every response
buffer through `axiom_buffer_release`; it can outlive its Runtime. Custom input
must register its own high-range source and retain the full returned contact
identity for every later batch. Delayed or foreign generations reject.

All Runtime calls and destruction run on the creating HWND thread. Callbacks are
borrowed and synchronous; copy operation bytes before returning and never reenter
the Runtime or throw. The C++ wrapper is non-copyable/non-movable to keep callback
addresses stable. Keep the DLL loaded until every handle/buffer is released.

Call `close()` until true before destroying the parent. It requests actual native
composition completion and rejects/pends while work is active. `abandon()` and the
C++ destructor are forced teardown, with no IME or persistence guarantee. Operation
callbacks mean in-memory commits, not a saved file. A transport/allocation failure
after invocation does not prove rollback; reconcile the resulting state/receipts.
Snapshots do not restore Undo history and do not embed resource blobs; persist and
republish matching resources using their manifest tokens. The known D07
Protobuf/Abseil injected-OOM hang remains unresolved. Physical IME/touch/DPI
acceptance remains separate from synthetic/native automated regression.

Image export (`imageExport: 1`, use matching SDK binaries) is a read-only
owner-thread query over committed content:

```cpp
auto image = runtime.export_image({{"format", "jpeg"}, {"scale", 2}});
// image.bytes is application-owned; image.value["value"] holds
// mimeType, width, height, world bounds and exact decimal-string generation.
```

Default export covers complete visible content with 16 output pixels of padding,
including objects outside the current camera. It excludes editor chrome and
uncommitted previews. `png`, `jpg` and `jpeg` are supported; JPEG is opaque. Options
match the Web `exportImage` contract, including bounds, scale, quality, background,
includePattern and optional generation fence. Limits are 8192 per axis and
16,777,216 pixels; oversized queries reject before raster allocation. Storage and
filenames belong to the caller. Response buffers retain the existing C ABI
copy/release ownership; no new DLL symbol or rendering handle is exposed. Automated Windows DLL and external-consumer verification runs in release CI;
physical device qualification remains separate.

Paper backgrounds (`paperBackground: 1`) use the existing `read_background()`
and `set_background(Json)` methods. The shared Session accepts `parchment` and
`notebook` with the same opaque `color` and RGBA `patternColor` as the Web SDK.
The modes survive Snapshot and Operation replay and use the same renderer for
live display and export. Paper snapshots require the `paper-background-v1`
reader capability.

Table/1 shares the Session `table` command vocabulary with Web (see the Web README).
The caller-side wrapper provides `table(Json)` and `readTable(id)`; command calls
must include the generation observed from readback. No new DLL export, internal
object handle or dependency header is required. Windows device/IME acceptance is
separate from the local Web and native tests.

`image(Json, bytes)` accepts `action: "replace"`, `mime`, and optional
`target: {objectId, generation, selectionRevision}` from the current selection.
Session rejects an outdated target with `STALE_SELECTION` before publishing a
resource or modifying the image. The same consumer buffer rules apply.

With `features.tableBulkEdit: 1`, `table(Json)` accepts `action: "fill"`
with `objectId`, `generation`, and RGBA `fill`, or `action: "clearContent"`
with `objectId` and `generation`. Read the generation after finishing any text
session. These calls use the same preimage, undo, and validation as Web.


Sketch appearance v1 uses the shared Session `appearance` vocabulary. The caller-side
wrapper has `appearanceCommand(Json)` and `readAppearance(defaults=false)`; no new DLL export,
C++ Runtime object or rendering handle crosses the ABI. Actions are read/readDefaults,
patch/defaults, begin/preview/commit/cancel. Forward the full eight-element decimal
stamp array and explicit eligible IDs for patch/begin; preserve both stamp and decimal
serial in preview/commit/cancel tokens. Readbacks/buffers follow the existing owned JSON
and C buffer rules. Rejections do not imply a commit. See the Web README for parameters,
applicability and seed/session lifetime. Web/native shared-path checks do not qualify
Windows DLL packaging or native HWND/IME behavior; those require a Windows build.


### Sketch v1 extended object capability

`readBuildInfo().features.sketchExtended === 1` / shared Session feature `sketchExtended: 1` extends appearance to VectorPath, Table grids and Section document boundaries. `strokeEligible`/`strokeExcluded` and `fillEligible`/`fillExcluded` report per-parameter applicability. Table grid paint remains exclusively in `table.setGridStyle`; generic stroke/fill patches reject when all selected targets are inapplicable. Group is not recursive.

`createVectorPath({commands, fillRule?, x?, y?, objectId?})` returns `{objectId, generation}` after shared owner application; omitted identity is allocated by Runtime. Commands are owned value tuples (`move`/`line`: `point`, `quad`: `control`/`point`, `cubic`: `control1`/`control2`/`point`, `close`), at most 4096, finite coordinates with absolute value ≤1e7, exact two-number points. Fill rule is `nonzero` or `evenodd`. `readVectorPath(objectId?)` returns owned canonical commands, transform, appearance and generation, never a mutable path or private engine handle. Windows caller-side equivalents take/return owned Json through the unchanged C transport ABI.

New paths always retain versioned appearance metadata even with sketch disabled; canonical curve geometry/fill rule are preserved. Open outlines are not implicitly closed. Snapshot reader capability `extended-sketch-v1` uses the additive internal bit 256 (current full profile 511); older profile 255 rejects these object extensions, including disabled metadata. SDK version 0.1.0 and styleVersion 1 are distinct. Preview/patch/error/thread/lifetime rules remain those of the shared appearance owner. This local development verification does not establish Windows DLL ABI qualification.

Windows keeps the existing `appearance(Json)` creation-palette control. Versioned object patch/session requests use `appearanceCommand(Json)` with `readAppearance(bool defaults=false)`, avoiding an overload that differs only by return type.


### Rounded corners / handwriting resources

Appearance values/patches add `cornerRadius` in object-local units [0,16384], independent of roughness. Radius0 clears the canonical property. Rectangle/triangle and Connector support it; `radiusEligible/radiusExcluded` report applicability, with mixed values only across eligible roots. The requested radius is clamped geometrically to prevent overlapping fillets. Existing preview/token/History semantics apply, and creation defaults materialize only on supported object kinds. Connector route/endpoints stay canonical; only its displayed interior bends round within obstacle constraints. Snapshot requires `rounded-corners-v1` (bit512).

The demo font picker offers Noto Sans CJK SC (default) and NearHub 手绘. The handwriting option uses Excalifont with Xiaolai for missing glyphs. The separate Demo font archive includes the upstream licenses. Formatting uses the existing font resource IDs, and the legacy Excalifont resource remains available for older documents.

The Demo has tools, appearance properties, text/object properties, then board tools. Create/edit/select text to choose the font; the selector is not an implicit mutation of unrelated objects or global settings. Assets keep original upstream names and copyright; UI display labels can be separate. Renaming/modifying a font does not remove its OFL obligations or transfer upstream design ownership. SDK0.1.0 remains an unpublished candidate; Windows DLL ABI requires separate Windows evidence.

Ink v2 caller-side wrapper adds `setBrushConfig(Json)` / `readBrushConfig()` using
the existing JSON command transport. Family values1..6 and explicit pressure source
1=simulated(default),2=device are shared with Web. No internal C++ BrushSession,
Skia object, allocation or STL ownership crosses the DLL ABI. Configuration is
copied and frozen per new session; invalid versions/enums/numbers reject. This
Mac/Web execution does not qualify a Windows DLL or a physical pressure device.

Round/marker package revisions 3/4 share the Web vector tuning controls through
`runtime.setBrushConfig(config)`. Config values
include thinning [-1,1], streamline/smoothing [0,1], easing (1..4), pressureModel
(1 timed speed, 2 distance proxy), startTaper/endTaper [0,4096] world units and
startCap/endCap booleans. Use `runtime.readBrushConfig()` for a copied configuration. These
are existing owner-thread JSON transport commands, not new exported C++/STL ABI.
Changes affect subsequent sessions; config v2 operations require a matching reader.
The initial pen is `round-handdrawn` revision 7, size 4 with zero thinning.
The eraser starts in whole-object mode. The current fountain pen (revision 10)
has width 4. Chalk (revision 6) and pencil (revision 4) have width 12.
Laser revision 3 uses a 4000-unit trail and a 4000 ms fade.
Explicit older preset revisions remain available.

Select `pencil-compact-v1` revision 4 for textured Pencil with timed-speed
simulated pressure. Revision 2 uses distance-based simulated pressure.
Pencil config v3 exposes
`minWidthRatio` and `maxWidthRatio` to the same JSON calls. The values are fractions
of `size`, satisfy `0 <= minWidthRatio <= 1` and `minWidthRatio <= maxWidthRatio <= 3`,
and default to 0.1 and 1 for Pencil. Operations and Snapshots with config v3
require a reader that supports the recorded range.
Actual Windows DLL/device qualification remains separate from native host tests.


Crayon `crayon-wax-v1` revision 8 uses the existing brush control JSON fields
and defaults to red (`#E03131`) and size 18. It renders mottled wax and directional tip
marks with built-in material 9. Reading these strokes requires a build that
supports that material. Revision 7 uses the same material and defaults to size 16.

Chalk and watercolor use the existing brush control JSON transport for pressure,
thinning, streamline, easing, pressure model, taper and caps. Watercolor
`watercolor-lite-v1` revision 4 defaults to light blue (`#73B9EF`) and keeps wash
width steady as pressure varies pigment concentration. Selecting this preset
binds built-in material 10. Reading these strokes requires a build that supports
it. Revision 1–3 strokes retain their original materials.


Object clipboard v1 reuses the bounded `clipboard` Session command through the
existing C/POD request/response transport. The caller wrapper provides
`copySelection`, `cutSelection`, `duplicateSelection`, `pasteObjects`; Copy owns its
returned bytes and JSON stamp, and Paste borrows input bytes only during the call.
The same shared Runtime performs identity remapping, scope/lock/stamp validation,
atomic History and operation publication as Web. Clipboard data contains no Runtime
pointers or STL objects across the DLL. Hosts own OS clipboard transfer; write must
succeed before invoking Cut with the captured complete stamp. Refer to the Web
README/object-clipboard-and-live-erase-v1 contract for v1 format, bounds, placement,
resource requirements and errors. Windows binary/physical input qualification must
be performed on Windows; macOS shared Runtime/Web checks do not establish it.


Version readback: `readBuildInfo()` reports `sdkVersion` (`X.Y.Z.Build`),
`sdkSemver` (`X.Y.Z`) and numeric `buildNumber`. npm `version` stays X.Y.Z with
separate buildNumber metadata. Local builds use Build=0; release artifacts share
one pipeline build number. See sdk/VERSIONING.md.

## Navigation

Call `runtime.setCanvasBounds(800.f)` and `runtime.setPanConstraint(false, true)`
for vertical scrolling on a fixed-width sheet. Use `runtime.setPanConstraint(true, true)`
and `runtime.setCanvasBounds()` to restore free navigation. The C ABI accepts
the equivalent JSON controls through `axiom_call`.
