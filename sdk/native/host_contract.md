# Native Host contract

`submitStroke` and `erasePath` use the same JSON requests and results as the
Web facade's programmatic round-ink contract in `sdk/web/README.md`. They run
on the owning Session thread through `axiom_native_call` or `axiom_call`; the
normal caller copies and releases response buffers using that ABI's rules.
They require explicit local-single-user permission. Their commit is not a
presentation or persistence acknowledgement. No internal brush/session,
selection, or document object crosses the native boundary.

The programmatic shape, text, cell, image, object-query, transform, style,
ordering, grouping and deletion
requests use the same Session transport vocabulary and concurrency rules as
the Web facade documented in `sdk/web/README.md`. Native consumers retain the
ABI's owner-thread and response-buffer ownership rules; the caller-side native
controller returns asynchronous results for reads as well as mutations.
The same Session offers canonical scene index, shape, plain-text, compact round
stroke and simple connector readbacks; the JS controller implements Scene JSON
import, export and patch on those calls. Its supported subset, conflict and
partial-result rules are in `sdk/api/scene-json.md`.
Disabled shape stroke color and width and disabled solid fill color survive
Operation replay and Snapshot restore. Non-default retained values require
readers supporting `retained-shape-paint-v1` (Snapshot v3 bit 32768). Hosts
must account for older peers before forwarding the new paint fields.

A Host must provide the existing Runtime platform seam, not a parallel editor:

1. Create one `Session` and open a document with a full 128-bit ID.
2. On view attach, create independent canonical and transparent preview Skia
   providers and bind both through `RuntimePlatformAccess::core(owner)`.
3. Convert native events into `PlatformPointerBatch`; Runtime owns hit testing,
   AutoIntent, pressure, brush geometry, erase semantics and commit.
4. Service `RuntimeFrameOpportunity`; present provider work and echo the exact
   work/generation receipt through `finishFrameOpportunity` and
   `receivePlatformPresented`.
5. On resize/lost, cancel contacts and transition provider generations; on
   rebind, preserve document/History and reject stale commands.
6. On unmount, detach providers and input only. Close is an explicit Controller
   action after data custody and IME completion.

The provider performs surface/context/present/readback only. It does not own
semantic objects, selection, history, brush profiles or viewport intent.

The Windows native view binding uses the host DPI for the HWND, logical
viewport, input and Windows Ink. The default 1080p ceiling fits the canonical
and Skia preview buffers into 1920×1080 pixels in landscape or 1080×1920 in
portrait. DirectComposition scales both buffers to the attached HWND.

## Selection cursor

On the UI owner thread, a mouse host can use `axiom_native_hover_cursor` instead
of `axiom_native_hover`. Supply the current session and attachment generation,
finite view-local coordinates in logical units and a writable `uint32_t*`.
The output lives in caller storage, is written synchronously and is never retained.
This non-reentrant call uses normal hover admission. A rejected or stale call,
or a leave at (-1,-1), clears the output. A missing output is invalid.

Zero uses the normal pointer. Values 1 through 4 mean EW, NWSE, NS and NESW
resize. Values 5 through 12 are double-ended curved arrows, starting at the
right and advancing clockwise in 45-degree steps. The same projected corners
drive pointer down. The host holds the cursor through a drag and clears it
on leave or cancellation. Hover never changes the document or history.

## Clear committed ink

A Session with `version.features.clearInk === 1` exposes `eraserDiameter` in
logical pixels and `inkStrokeCount` in its ordinary state response. Send
`{"command":"control","kind":"eraser","mode":2,"diameter":40}` to set the
diameter. Mode 1 erases whole objects and mode 2 erases locally.

Use `{"command":"control","kind":"clearInk"}` on the attached owner thread
with no payload bytes. This uses the existing control receipt and session
lifetime rules. Active contacts report BUSY. Non-writable ink or a cascade
into another object rejects the operation. See the [v1 undo and no-op semantics](../../docs/planning/sdk/js-v1-contract.md#eraser-diameter-and-ink-only-clear).
The Windows annotation overlay's separate `clearCanvas` command still clears
all object types. No native export or ABI change is required.

## Shared Skia preview hold

Use the [diagnostics commands](../../docs/planning/sdk/js-v1-contract.md#skia-preview-hold-after-presentation)
on the attached session to read or set the post-presentation hold in milliseconds.
The Runtime schedules each opaque stroke separately. Surface reattachment restores
the session setting. Native ink previews keep their own timing.

## Android and Windows Demo canvas resolution

The Android RN Demo passes the private integer startup option
`androidCanvasResolution: 1080` before attaching its first view. Omission
keeps Android's native pixel size. Both Android EGL surfaces use the same
fitted extent, with the original logical size and density for input. The
vendor ink overlay retains its own display geometry.

The Android and Windows Demos use the private `androidCanvasResolution`
and `windowsCanvasResolution` commands respectively over `axiom_native_call`.
These host commands do not add a public Controller method or native ABI.
`read` returns `attachment` as a decimal generation
string and `limit`, `renderWidth`, `renderHeight`, `windowWidth` and
`windowHeight` as integers. `set` requires that attachment string and an
integer `limit`. Zero uses the host pixels directly. A value from 240 to 4320
sets the short side of a 16:9 ceiling, transposed for portrait. The renderer
fits the viewport into the ceiling without supersampling. The setting belongs
to the session and applies to subsequent window resizes. The companion Windows
annotation host has its own presentation policy.

Both actions require an attached view on the owner thread and use the existing
native transport ownership rules. A successful `set` reports the applied
extent. A change during an active contact returns `BUSY`, a superseded view returns
`STALE_ATTACHMENT`, and a failed rebind returns `SURFACE_REJECTED`. The
command configures native presentation only. The existing Runtime owners
continue to provide document state, camera, History and the logical dimensions
in `readState().surface`.

## Android ink presentation feedback

The [Android view and session](../android/README.md) implement the managed
host for Kotlin, Java and React Native. This module owns the Android
attachment, input and driver. The RN adapter maps controller tokens to
sessions and supplies the same view. Use one host per canvas. A custom NDK
host that only loads the C library still owns its window and presentation.

Android and Windows use the same preset and paint rules. By default the
host attempts acceleration only for `round-regular` and `round-handdrawn`,
using the current base width, board-adjusted RGB and effective alpha.
Opt out with `{"androidInkPreview":{"enabled":false}}` in the managed
Android session or `{"windowsInkPreview":{"enabled":false}}` on Windows.
Both managed preview settings also accept `roundSkiaPreview` (boolean,
default true). False permits the platform preview alone for an accelerated
round preset. All other presets retain their ordinary live brush preview,
including when the host enables acceleration for additional brushes.
These switches control transient presentation and preserve normal input,
document operations and undo. Android strategy selection is local to Android.

The development extension after 2.2.0.123 reports host availability, separate
from per-point admission and presentation. Android View hosts can subscribe
through [AxiomAndroidSession](../android/README.md#preview-events). Ordinary
Windows DLL and WPF hosts use [event mask 4](../windows/README.md#availability-notifications).
The [RN controller](../react-native/README.md#observing-pen-acceleration-on-android-and-windows)
samples each platform's preview command on its existing event pump. There is
no new export or callback in the low-level Native C ABI. In particular,
`axiom_native_call` on Windows reads the state with `windowsInkPreview`,
and a bare Android NDK host owns its own layer and readiness.

Android hosts that draw an independent temporary ink layer can use
`axiom_native_android_ink_input` in place of `axiom_native_input` for the
same batch. Pass the same owner-thread session and current attachment
generation. Initialize the caller-owned output with `sizeof(axiom_android_ink_feedback)`
and `AXIOM_NATIVE_ABI_VERSION`. The function reads or writes these value
records synchronously. It retains no caller pointer, and existing ABI v1
layouts stay valid.

`admitted` identifies live ink routing after Runtime processes a down or move.
Request style with `read_style = 1` to also receive the eligible brush kind,
nominal width in view units and effective paint (straight RGBA including
brush opacity). RGB already reflects the current board color mode. A fixed
platform preview color overrides this RGB directly. The result distinguishes
round presets and other persistent writing brushes. The host can acquire
style when a contact first becomes ink and request only routing facts on
subsequent moves. If a successful lift
commits the stroke synchronously, `committed_generation` is the nonzero document
generation following that commit. Otherwise it is zero. These facts do not
publish a separate operation.

`axiom_native_android_ink_frame` services the same frame as
`axiom_native_frame` and returns the last acknowledged canonical EGL
generation for the current surface. Zero means no acknowledged frame.
Use this value with the lift receipt to retire a temporary stroke. EGL
acknowledgement means the frame was queued to the surface, with display
composition occurring asynchronously. Reset all retained visuals on
detachment, resize or loss of focus. Invalid ABI records, wrong threads and
stale attachments follow the existing native status rules.

The additive Android entry `axiom_native_android_ink_covered_frame` accepts the
same session, attachment and caller-owned output as `axiom_native_android_ink_frame`,
plus the current source and pointer IDs. Use it only while a layer displays
the current round contact reported by `ink_input` with `read_style = 1`.
This hint lasts one frame. It suppresses duplicate live drawing only for
that single admitted contact. Ink geometry and canonical work still advance.
Use the ordinary frame on loss, release or contact change. A stale attachment
is rejected. A missing or mismatched contact results in an ordinary frame.
The ABI v1 structures and existing functions are unchanged. Pair this
managed host with the matching Android runtime.

## Board color mode

Check `version` for `features.boardColorMode === 1`. On the Session owner
thread use one of these complete JSON requests with no binary payload.

```json
{"command":"boardColorMode","action":"read"}
```

```json
{"command":"boardColorMode","action":"set","mode":"dark"}
```

Both return `{"ok":true,"value":"dark"}` or the corresponding `"light"` value.
Only these two case-sensitive strings are accepted. Invalid requests return
`INVALID_ARGUMENT`. Existing borrowed request and owned reply buffer rules,
non-reentrancy and native input busy checks apply. Continue servicing frames
after a change. Every Session starts in light mode and retains the setting
across surface reattachment. Dark mode flips HSL lightness from `L` to `1 - L`
for all paints before blending, preserving hue, saturation and alpha.
Apply the same transform to convert a displayed picker color to authored RGB.
Raster images keep their pixels. Document reads, exports, Operations and History keep
authored colors, including strokes drawn while dark mode is active.

## CPU offscreen sessions

`axiom_native_create_headless` creates a logical viewport and opens the same
Session and Runtime used by the native view binding, without a platform view.
Call `axiom_native_initialize` first, and use its owner thread for creation,
requests, pump, and close. Calls are non-reentrant. Width and height must be
1..16384 logical pixels at DPR 1; exported image bounds and scale are separate.
The caller supplies ordinary creation JSON, including `permission` and optional
restore metadata, and optional snapshot bytes. Inputs are borrowed during the
call. On failure no session is returned; on success close the returned token.

Use the existing `axiom_native_call_binary` commands and buffer ownership rules.
`axiom_native_headless_pump(session, steps)` performs 1..1024 owner frame
opportunities; one step is not preemptible. It does not guarantee a deadline,
completion, presentation, or durability. Inspect command receipts and pending
status; a caller timeout after dispatch can leave an unknown outcome. This
mode has no view attachment or platform input. Its image export uses the normal
CPU raster PNG/JPEG path and validates font and image resources; see the
`fonts` and `resource` commands below. Runtime commit is distinct from storage.
No Scene JSON coordinator or AXMB storage is provided by these exports.

## Managed fonts

The attached Session advertises `version.features.managedFonts = 1` and
binds Noto Sans Latin Regular and Excalifont Regular during startup.
`axiom_native_call` and the Windows `axiom_call` accept the same `fonts`
command family. These commands use the ordinary owner-thread, attachment,
reentrancy and buffer rules.

- `{"command":"fonts","action":"list"}` returns `value` as an array of
  `{key,label,loaded}` values. Readiness describes this Session.
- `{"command":"fonts","action":"plan","key":"noto-sans-cjk-sc"}` returns
  `value: {requested,pending,failed}`. With no `key`, `requested` is null
  and the plan covers fonts referenced by committed text, including after
  replay. A keyed plan has `requested: {key,label,fontId}` or rejects
  with `UNKNOWN_FONT`. `failed` contains `{fontId,reason}`. Each pending
  face has `key`, `label`, the complete lowercase 32-digit `fontId`,
  `sha256` with a `sha256:` prefix, positive decoded `byteLength` capped
  at 32 MiB, `path` relative to the archive's `fonts/` directory or null
  for embedded bytes, and `fallback` as an ID or null. Dependencies
  appear before the faces that use them. The Windows DLL can also
  supply the resolved `assetBase` as a UTF-8 absolute path.
- For each pending face, use the version-matched asset directory or
  byte source. Report decoded byte progress while reading it. Then
  issue `{"command":"fonts","action":"bind","fontId":"<id>"}` with the
  binary buffer, or omit binary input for an embedded face. The
  Session copies the input during the call and revalidates the current
  descriptor and fallback. An OK reply contains `value: true` for a
  new binding or `false` for a face already ready. The C caller owns
  the input and releases the output through the existing buffer API.
  `FONT_BYTES_REJECTED` is an asset failure, `FONT_UNSUPPORTED`
  indicates an unavailable official identity, and
  `FONT_BINDING_FAILED` indicates owner rejection or decode failure.

Start restore after snapshot attachment and any journal replay. The plan
matches the precise 1.6.0 IDs even when they were implicit in the old log,
and SHA-derived 2.x IDs when the manifest matches the official face and
fallback identity. Missing third-party IDs are reported as unsupported.
Continue processing other targets after a failure. A binding refreshes text
presentation and leaves the saved manifest, Operations, Undo and formatting
unchanged. No public C export, ABI version or schema revision is required.

## Host-supplied fonts

`version.features.fontImport = 1` advertises `text/importFont`. The attached
session accepts `{"command":"text","action":"importFont"}` with the font in
the binary request span. `axiom_native_call` borrows that span for the call
and the Runtime retains its own validated copy. The response is an owned
buffer with `value: {fontId, family}`. Release it with the existing buffer
release API. The Windows C ABI offers the same request via `axiom_call`.

The input is a single-face TTF or OTF of up to 32 MiB with an upright
weight-400 face. Optional `fallback` names an existing standalone font
resource with its full 128-bit lowercase hexadecimal ID. Run calls on the
owner thread outside callbacks. A closing, busy or detached session follows
the existing command admission rules. `FONT_DECODE_FAILED` identifies invalid
or incompatible font data. `INVALID_FONT_FALLBACK` identifies an unavailable
fallback identity. `RESOURCE_REJECTED` reports a resource registration or
binding failure. Retry with the original input if an earlier attempt registered
its manifest entry. The same bytes and fallback reproduce the same ID;
after snapshot or log recovery, that import rebinds the saved entry locally.
Importing a new font publishes a resource operation and the host retains
its bytes. Text defaults and formatting use the established text commands.

## Native marked text and selection

`version.features.nativeTextInput = 1` advertises `textInput` over
`axiom_native_call`. Use the current `text/snapshot` token and next `sequence`
for each event. Both `sequence` and `composition` are unsigned 64-bit decimal
strings. For **begin** (`kind: 0`), send the current replacement selection in
`range` and a new positive, increasing `composition` ID for that editor session.
For **update** (`1`), **commit** (`2`) and **cancel** (`3`), send the current
`composition` ID and the snapshot's `replacement` range. Only commit contains
the native IME's confirmed result. Updates may carry `preeditSelection` relative
to the marked text. For normal **replace** (`4`) and **select** (`5`), set
`composition` to `"0"`. Optional `effect` defaults to `"0"`; a commit after
Runtime requests native completion must echo the snapshot's effect. A failed
native completion may be signalled with `kind: 6` and that effect.

Ranges are two nonnegative integers in UTF-16 code units (`[start, length]`).
Pass replacement or marked text in `units`, an array of up to 65536 UTF-16
code units. The Runtime validates session identity, sequencing and UTF-16
boundaries. The call is synchronous on the session's owner thread. A success
reply has `ok: true` and the Runtime `status` `2` (observed) or `3` (applied).
The transport acknowledges successful receipts before returning. Read a fresh
snapshot before sending another event after a rejection. A reply buffer is
owned by the caller until `axiom_native_buffer_release`. The existing `textEdit`
command remains available for replacement and selection.

On Windows, the native SDK tries Windows Ink automatically for a same-thread
child HWND. The SDK routes pen, mouse and admitted finger strokes for round
pens through the Windows Ink host. Axiom retains touch gesture arbitration.
Ordinary submitted pointer batches keep their existing semantics.
Input and camera or tool changes serialize on the
owner thread. A camera or tool change can return `BUSY` while a Windows stroke
is active. On release the SDK delivers one completed stroke to the existing
Runtime brush owner and retires the temporary stroke after qualified canonical
presentation. `version.features.windowsRoundInk` is `1` for an
initialized InkPresenter attachment and `0` for the Skia fallback. The HWND
ownership, ABI v1 layouts and attachment generation rules apply.

By default the two round presets follow brush color, effective opacity and
width. Both delays are zero and handoff follows presentation. RNW forwards
the startup JSON unchanged. Pass `{"windowsInkPreview":{"enabled":false}}`
to disable acceleration while keeping the session configurable. The legacy
`windowsRoundInk: false` excludes the presenter and its command entirely,
and still conflicts with a `windowsInkPreview` object.
The attached owner can use `axiom_native_call` with the
[`windowsInkPreview` command](../../docs/planning/sdk/windows-consumer-v1.md#windows-ink-preview-settings).
This command is scoped to the session token. Detach stops the presenter and its
timers, calls while detached return `NOT_ATTACHED`, and reattachment reuses
the settings. Ordinary pointer batches keep their attachment generation.
The call borrows JSON only for its duration and returns a caller-released
reply buffer. ABI v1 and the existing UI-thread and reentrancy rules apply.


## Touch policy

The owner-thread Session command `touchPolicy` uses `action` values `read`,
`set`, and `reset`. A set includes a `policy` object, for example:

```json
{"command":"touchPolicy","action":"set","policy":{"penFingerMode":"separated","palmMode":"smartEraser","palmEraser":{"mode":"object"}}}
```

The response value is a complete per-Runtime configuration. The default is
`unified` and `off`; nested `stylusThreshold`, `palmThreshold`, and `palmEraser`
dimensions use screen logical pixels. The optional `palmEraser.mode` accepts
`object` (delete whole writable ink strokes), `partial` (clip the swept area),
or `followTool` (initial/reset default, resolve the eraser preference at each
palm Down). Patches preserve omitted fields. This applies only to smart palms
while drawing and never changes the selected tool or its settings. Updates affect subsequent contacts and are
not persisted or synchronized. The Runtime recognizes system pens first;
missing or ambiguous contact sizes do not authorize palm erase. The Windows
pointer-message adapter checks `TOUCH_MASK_CONTACTAREA`; the Windows Ink
presenter checks both HID width and height usages through `HasUsage` before
marking `ContactRect` usable. WinRT reports that rectangle in DIP. Android
requires both contact axes from the input device; Apple contacts without two
reliable dimensions retain ordinary touch behavior. A second local
writer interrupts the active palm until it lifts. Smart erasing requires an
explicit `localSingleUser` permission context and is cancelled when the
permission or object-lock context changes. Existing ABI ownership,
owner-thread, error, close, and permission rules apply. Calibrate thresholds
against grouped samples on the actual device before enabling smart erasing.
