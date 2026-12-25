# Windows consumer SDK v1 execution contract

The [cache diagnostics extension](diagnostic-cache-profiles.md) uses the
existing startup JSON and `axiom_call` with the same C ABI.
The [live ink preview color setting](js-v1-contract.md#live-ink-preview-color)
also uses `axiom_call` and applies to the SDK's Skia preview surface.
For `features.inkPreviewHold === 1`, the C++ wrapper exposes
`readInkPreviewHoldMs()` and `setInkPreviewHoldMs(ms)` over the same ABI.
The [Skia hold](js-v1-contract.md#skia-preview-hold-after-presentation)
is independent of the Windows Ink hide policy.

The user authorized JS frame closure, complete Windows DLL consumption and a
matching prerelease in that order. This record binds the implementation choices
for that already authorized work at base
`0074763f2a5d167b24887c37558904e942a502a6`; the historical SDK-01 candidate and
native Canvas C ABI proposal remain unchanged.

### Board color mode

When `buildInfo().features.boardColorMode` is 1, the caller-side C++ wrapper
provides `readBoardColorMode()` and `setBoardColorMode("dark")`. Both return
the applied mode as an application-owned string. `axiom_call` uses the
[shared native commands](../../../sdk/native/host_contract.md#board-color-mode)
with the existing owner-thread, callback and buffer rules. Dark mode maps
HSL lightness `L` to `1 - L` for all board paints, preserving hue, saturation
and alpha. Commands and reads retain authored colors. Windows InkPresenter
refreshes the brush at an idle input boundary. A busy presenter may reject
a change with `AXIOM_BUSY`. Retry once the contact has ended. The setting
does not finish the text editor or publish a document edit.

### Consumer boundary

The consumer binary is `axiom.dll`. It statically consumes the accepted locked
dependencies internally. Public C++ clients include the SDK header and link
only its import stub; explicit LoadLibrary clients may use the C entry points.
No caller must find/link Semantic, Skia or Runtime component archives. The DLL
must not initialize a Runtime inside DllMain.

The DLL boundary uses ABI-versioned POD config/input records, opaque monotonic
handles and SDK-owned response buffers with size/copy/release functions. No STL
container, C++ exception, CRT allocation or internal Semantic type crosses it.
The C++ facade is compiled in the application and owns its strings/vectors and
JSON readback values. Its small bundled JSON header is an implementation helper,
not a link dependency. Commands and readback use the same bounded, explicitly
decoded control vocabulary as the JS SDK; no arbitrary semantic JSON Patch,
operation construction or new History owner is introduced.

One handle owns one existing RuntimeComposition, public Facade and Windows
adapter on its creating thread. Multiple handles are independent. A handle is
never reinterpreted as a pointer; unknown, destroyed, wrong-thread or foreign
contact identities reject. Caller callbacks are borrowed, owner-thread,
non-reentrant and cannot throw across the boundary. Operation bytes are real
encoded local operations, not notifications of persistence.

Window input/IMM32 adapters retain real native facts, source/pointer/generation,
history, cancel, focus, candidate geometry and confirmed composition semantics.
They reuse the current validated Minimal Host collectors. The application still
owns its HWND/message loop, storage and networking; the SDK supplies attach,
native-message and frame/pump facilities, not a second platform application.
Controls, selection, Group/Section, rich text, Image/Crop, Connector/Sticky,
snapshots, operations and resources reuse their existing Runtime owners.

Control close must finish native composition through the existing effect/fact
lane. A pending close is not success and must not destroy a borrowed HWND or
silently discard composition. Force/abandon teardown is distinct and makes no
asynchronous IME or persistence guarantee. No callback or borrowed HWND access
may continue after successful shutdown.

Assets have an explicit module-relative or configured root, independent of CWD.
Required ICU data remains a shipped runtime asset
unless embedded through a separately verified loader. Licenses remain included.
The default release contains DLL, public headers, import stub, assets, CMake
consumer config and an actual out-of-tree application. Component archives and
full dependency SDKs are not consumer payload.

The ordinary child HWND automatically tries Windows Ink. A startup object
containing only `documentId` gets the default policy. The optional legacy
`windowsBoardInkPreview` Boolean defaults to true for this host.
`version.features.windowsBoardInkPreview` is `1` if InkDesktopHost initialized
and `0` for ordinary Windows input and Axiom preview fallback.

The Windows Ink thread accepts pen, mouse and touch contacts for the round
presets. It sends measured samples to the HWND owner. Axiom draws its selected
brush preview from the same samples. Axiom's touch arbitration admits finger
strokes to the overlay and retains its viewport gestures.

Ordinary child canvases (including WPF), RNW and InkPresenter annotations
default to a round-tip Direct2D overlay on InkDesktopHost. In this mode the
independent input callback queues
preview copies without waiting for graphics submission. The host groups
pending moves by contact and expedites presses, touch admission, lifts and
cancellations. Each update reconstructs the dirty
region from measured samples and a temporary tip. The current implementation
limits the visual lead to 16 ms of motion, four sample spacings and 48 physical
pixels. A sharp turn, lift or cancellation removes the lead. A 32 ms inactivity
timer retracts it on a pause. These tuning values are private to presentation.
Only measured points enter Axiom input, History, snapshots and Operations.
With `roundComposition="inkPresenter"` the system draws the temporary round
stroke and handles its wet ink. Both modes use the existing Windows Ink
handoff. Switching leaves the brush, document, history, and Skia preference
intact. Rotated marker tips retain system drawing. The separate delegated
trail is unchanged.

Concurrent contacts each have their own preview lifetime. Axiom commits each
completed stroke once through History and OperationEngine. Windows Ink keeps
the released preview until Axiom submits the canonical frame for that stroke
and Windows completes composition. Cancellation clears the active preview.

The optional startup integer `windowsInkReleaseHoldMs` accepts 0 to 1000
milliseconds and defaults to 0. For the child canvas and the ordinary
InkPresenter annotation preview, the SDK starts the hold when composition is
confirmed and then retires the committed preview. New contacts can draw during
the hold. An editing command can retire a composed preview before the hold ends.
Owner-thread command and close rules and the ABI v1 POD layout apply.

### Windows Ink preview settings

For ordinary child canvases, annotations and RNW the SDK defaults are
`enabled=true`, `brushMode="round"`, `color="brush"`, `opacity="brush"`,
`showDelayMs=0`, `hideAfter="presented"` and `hideDelayMs=0`. Width follows
the selected brush at the current scale and DPI. Explicitly setting the older
board switch to true uses the same defaults. The previous blue board preview
can be requested with `{"windowsInkPreview":{"color":"#006eff","opacity":0.5}}`.

The optional startup object `windowsInkPreview` overrides the legacy options
field by field. With `{"windowsInkPreview":{"enabled":false}}` normal input
remains active and the session still accepts read and configure commands.
The legacy host-specific false switches exclude their presenter entirely.
Combining such a switch with preview settings for that host is invalid.
The legacy annotation blue and clear-on-release switches keep their original
defaults, including round-family and marker eligibility (`roundAndMarker`).
The delegated annotation trail is a separate capability.

The RNW child HWND uses the same live board input path as the Windows
board. Pen, mouse and accepted finger strokes share preview settings. The
Runtime arbitrates touch before Windows Ink reveals a finger stroke. A pinch
or two-finger pan does not draw. When InkPresenter handles a contact, the
host does not submit a duplicate pointer batch. With acceleration disabled
or unavailable, the host continues to supply ordinary pointer input.

The owner thread uses `axiom_call` or `axiom_native_call` with
`{"command":"windowsInkPreview","action":"read"}` or
`{"command":"windowsInkPreview","action":"configure","settings":{...}}`.
`version.features.windowsInkPreview = 1` advertises the command.
Success returns `{ok:true,value:{settings,status,reason,recoveryCount}}`. Status is `ready` for an
initialized presenter, `disabled` when switched off, or `unavailable` while
ordinary input handles a missing or failed presenter. Enabled hosts retry on
idle frames with bounded backoff, preserving the document, viewport and
settings. An explicit `enabled: true` can request another retry cycle. A
fallback contact keeps its input path through release or cancellation.
Availability and brush eligibility are independent. Both requests use the existing UTF-8 JSON buffer ownership
and thread rules and accept no binary payload.

The development extension after 2.2.0.123 adds the two readback fields
`reason` (`presenterUnavailable` during fallback, otherwise null) and
`recoveryCount` (session-local successful returns after a missing presenter
entered the idle retry path, saturating at UINT32_MAX). The ordinary and
annotation DLL hosts expose `version.features.windowsInkPreviewEvents = 1`
when the presenter path was requested, even during fallback. Native C
`axiom_native_*` has no event subscription. The legacy opt-out that omits
the host also omits this capability.

Use `axiom_subscribe` with `AXIOM_EVENT_INK_PREVIEW` (4), optionally ORed with
the existing masks, and release the uint64 token via `axiom_unsubscribe`.
`axiom_dispatch_events` delivers the initial then changed readback values
on the owner thread even without document edits. The JSON value is borrowed
UTF-8 with no binary payload. Copy it before returning, without SDK reentry.
Return zero to acknowledge. Nonzero retains the previous acknowledged value
for comparison on the next dispatch. Short transitions may coalesce.
A disabled presenter remains observable. Unsupported hosts reject this
mask with `AXIOM_REJECTED`. Unknown masks reject with `AXIOM_INVALID_ARGUMENT`.
Existing 64-listener limit, wrong-thread, handle and close rules apply.
The ABI v1 layout, DLL export set and document wire formats are unchanged.

On Windows 11, asynchronous system input work can outlive the presenter
thread. The host retains the already loaded system InputHost module until
process exit. By default, closing a board releases its presenter and graphics
resources as well as all session state.

The optional ABI v1 exports `axiom_windows_ink_begin` and
`axiom_windows_ink_end` bound reuse to the host UI thread's lifetime. A host
opening many boards can begin once before the first board and end once after
the last close, before unloading the DLL or leaving the thread. Dynamic
consumers must resolve both exports before use. Old DLLs and consumers
without a scope retain the original lifetime. No struct layout changes.

Begin accepts a non-null output pointer and returns a nonzero opaque 64-bit
token on success, or zeros the output on failure. Nesting returns
`AXIOM_BUSY`. End takes the token by value. Zero, stale and foreign-thread
tokens return `AXIOM_INVALID_HANDLE`. End returns `AXIOM_BUSY` while a scoped
presenter is active. Retry after closing it. Both calls reject callback
reentry with `AXIOM_REENTRANT`. A successful end joins the Ink hosts, balances
the scope's COM initialization and invalidates the token. Keep an existing
COM apartment alive through end.

Each active presenter remains exclusive. Up to one idle board backend and
one idle annotation backend can stay detached on that thread. No borrowed
window, input subscription, timer, contact, stroke or document is reused.
A failed detach or unsafe handoff discards the backend. On affected Windows
and graphics driver versions, retiring a presenter can leave OS handles
until process exit. Use a single scope per UI lifetime, not per document.

| Field | Accepted value and effect |
| --- | --- |
| enabled | Boolean. Disabling returns contacts to normal Axiom input. |
| roundComposition | `direct2d` (default) or `inkPresenter` for accelerated `round-regular` and `round-handdrawn` previews. Check for this field in settings before configuring an older SDK. |
| roundSkiaPreview | Boolean, default true. False suppresses Skia for accelerated round contacts on live boards. Other contacts keep their regular preview. |
| brushMode | `round` for the two round presets, `allInk` for persistent writing brushes, or `roundAndMarker` for the legacy Windows family filter. Laser is always excluded. |
| color | `brush` follows the board color mode. An explicit #RRGGBB value stays fixed in both modes. |
| opacity | `brush` for brush alpha multiplied by opacity, or a number from 0 to 1. Zero uses the ordinary input path. |
| showDelayMs | Integer 0–1000 from initial contact. Contacts overlapping a visible stroke share its layer. A stroke ending before display still delivers its input. |
| hideAfter | `presented` waits for the matching composed frame. `lift` uses InkDesktopHost release independently of the owner render loop. |
| hideDelayMs | Integer 0–1000 added after the selected event. The board retires each Windows custom-drying batch together. |

Both delays default to zero. A valid patch updates only supplied fields and
applies to subsequent strokes on this session. Unknown fields, invalid values
or malformed requests reject atomically with `INVALID_ARGUMENT`. Unrequested
hosts return `UNSUPPORTED`. An active contact or pending handoff can return
`BUSY`. A failed presenter update returns `SURFACE_REJECTED` and falls back to
regular input. The setting produces no Operation, undo entry or snapshot data.

### Annotation host

The Windows annotation host uses the optional `windowsAnnotationOverlay` startup
boolean. A true value requires a same-thread top-level owner HWND. The SDK owns
the hidden transparent popup and returns its borrowed HWND through `axiom_window`.
The host controls placement and visibility while the existing Windows adapter
collects input. The opened session reports `features.windowsAnnotationOverlay: 1`.
`clearCanvas` is a control command for that session. It uses the ordinary control
receipt and commits one undoable delete operation for the document objects. Empty
clear succeeds without a History entry. An active contact blocks clear. ABI v1
handle, buffer, thread and teardown rules apply.

An annotation overlay keeps its creation-time DPI mapping between logical
canvas coordinates and client pixels. The host updates the popup bounds on
display changes. The SDK resizes its surface pair to the new physical extent
and preserves the pixel position of committed annotations within that popup.
The overlay uses the active annotation tool for touch contacts and consumes
wheel input. It rejects the `pan`, `zoom` and `fit` controls and selection of
the pan tool with `UNSUPPORTED`, keeping its camera fixed to the screen.

Passing only `{"windowsAnnotationOverlay":true}` enables the annotation
presenter by default. Explicitly selecting `windowsAnnotationNativeInk`
suppresses that default. Requesting both presenters explicitly is invalid.
An annotation presenter session reports `features.windowsAnnotationInkPresenter` as `1` when
the Windows Ink host initializes or `0` when Axiom supplies the fallback. For
round-tip pen presets, Windows Ink owns touch, pen and mouse
collection. The shared overlay draws with the selected brush color and opacity.
Touch in this route belongs to inking. The InkDesktopHost sends an owned copy
of the measured points to the SDK owner thread only on release.
The existing Runtime input owner commits the whole stroke through BrushSession
and OperationEngine. The native visual retires after Windows composes the
canonical frame for that stroke, through the same handoff as the child canvas.
Editing controls and controlled close can return `AXIOM_BUSY`
while Windows owns an active stroke. ABI v1 and its existing borrowed HWND,
owner thread and buffer lifetimes apply.

The optional Boolean `windowsAnnotationInkPresenterClearOnRelease` requires
the InkPresenter option when enabled. It composites the selected brush color
and opacity in the native layer and clears that layer on release before the
SDK owner commits the copied stroke points.

The optional Boolean `windowsAnnotationInkPresenterBluePreview` requires the
InkPresenter option when enabled. It draws a translucent blue contact indicator
for latency observation. The InkDesktopHost clears the indicator on release
and delivers the collected points for the regular Runtime brush commit.

The annotation host can also set the optional `windowsAnnotationNativeInk`
startup Boolean. A true value requires the annotation overlay and opts into
the blue comparison trail. The opted-in session reports
`features.windowsAnnotationNativeInk` as `1` when DirectComposition created
the trail or `0` when the Axiom layers provide the fallback. The same collected
Windows pointer batches enter the existing input owner. The widened comparison
trail stays visible around the live Axiom preview and retires at canonical
presentation or on cancellation. Touch enters the native trail after the
Runtime input owner classifies its contact as ink. The native trail has no
document or History identity. ABI v1 retains the same handle and ownership
rules.

Required proof includes the real pending-frame browser RED/GREEN, ZIP and npm
external JS/TS consumers, strict native DLL build, import/export inspection,
outside-checkout C++/LoadLibrary consumers, multiple Runtime/CRT/lifecycle and
stale-identity rejection, supported facade command coverage, real native HWND
input/IME routing, existing affected regressions and same-revision artifacts.
Synthetic tests remain distinct from physical IME/touch validation. The known
D07 OOM and separately recorded legacy failures are not silently closed.


Object clipboard v1 uses the existing C/POD Session transport and caller-side `axiom.hpp` methods. Requests/results remain value DTOs plus owned bytes and complete integer stamps. No DLL export, internal pointer, CRT ownership or public Runtime exposure is added. See `../object-clipboard-and-live-erase-v1.json`; actual Windows ABI/input qualification remains required on Windows.


Version identity increment (0.4.4): the existing read-only `version` Session command
returns `sdkVersion` as X.Y.Z.Build, `sdkSemver` as X.Y.Z and lossless numeric
`buildNumber` (0 for local builds, positive for release builds). Root JS exports
SDK_VERSION, SDK_SEMVER and SDK_BUILD_NUMBER; generated wrappers/declarations and
engine must match. This adds value metadata without exposing Runtime owners,
changing DLL exports, buffer lifetime, owner-thread/reentrancy or receipt semantics.
See sdk/VERSIONING.md for immutable npm/tag and build lifecycle rules.

Managed fonts use the existing `axiom_call` transport. The DLL supplies Noto
Sans Latin and Excalifont at startup and resolves default external assets
from `fonts/` under its configured asset root. The caller-side wrapper
provides `listFonts`, `loadFont` and `loadFonts`. These are owner-thread
calls with caller-owned results and progress values. See the shared
[native font transport](../../../sdk/native/host_contract.md#managed-fonts).

Scene JSON adds JSON commands on the existing Session transport; it adds no C
ABI symbols, C++ Runtime pointers or cross-CRT ownership. The caller-side JS
controller composes the bounded import/export/patch behavior in
`sdk/api/scene-json.md`. Native Session calls remain owner-thread, non-reentrant,
and use the existing response-buffer ownership rules. Windows DLL packaging
and HWND execution need independent platform verification.
The additive `readObjectHierarchy` Session JSON read uses the existing `axiom_call`
transport and buffer ownership rules. It returns bounded canonical identities,
parent IDs, kinds, parent-local transforms and direct selection flags, with
decimal generation and selection revision; identity order is not stacking order.
The owner-thread and non-reentrant ABI rules remain unchanged. This change adds
no DLL export; a Windows build and external DLL consumer require separate proof.
