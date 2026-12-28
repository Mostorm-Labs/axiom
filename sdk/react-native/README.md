# @mostorm/axiom-react-native (2.10.12 package)

Private local Demo input. Use [same-checkout preparation](../../demos/react-native/README.md). These packages are no longer published.

### NearHub legacy page import

On a fresh, attached controller, `await controller.importLegacyJson(pageBytes,
{onProgress, signal})` accepts a host-decoded UTF-8 page. For incremental input,
use `await controller.beginLegacyImport()`, await `append(batchBytes)` for each
complete `{version:1,rows:[...]}` envelope in source order, then `finish()`.
The SDK divides large envelopes internally. Keep each `Uint8Array` unchanged
until its Promise settles; call `cancel()` and discard the staging document on
failure. SQLite/MessagePack, assets and snapshot persistence belong to the host.
After attaching the canvas and importing, read the native state with
`const state = await controller.readState()`; its public return type is
`Promise<RuntimeState>`. Use `state.generation` when requesting a snapshot,
with the host-supplied checkpoint revision and frontier. After restoring a new
controller and attaching its canvas, await its `readState()` in the same way.
The source integration guide specifies limits, progress and platform status.

This package exposes the shared async Controller and Fabric `AxiomCanvasView`
contract for the React Native development lanes below. The same TypeScript calls are used on
Windows/RNW, macOS/RN macOS, Android and iOS. Native implementations must bind
one Session to one view and route pointer samples directly to Runtime.

The package is not yet a qualified platform release. `AxiomNative` is a required
TurboModule and fails closed when the native implementation is absent. Platform
hosts must provide canonical and independent transparent preview Skia surfaces,
actual input/IME/frame receipts, resize/lost/rebind handling and opaque token
validation. No POC05 state or renderer is used as a product owner.

## Board color mode

Use `await controller.setBoardColorMode('dark')` to flip HSL lightness
from `L` to `1 - L` for board paints and `'light'` to restore authored colors.
`await controller.readBoardColorMode()` returns the applied mode. Check
`(await controller.readBuildInfo()).features.boardColorMode === 1` when
supporting older builds. The Demo applies its theme to each visible board.
The setting is local to the Session and preserves hue, saturation, alpha,
raster images, document state, History and export colors. The Demo converts
between displayed and authored colors with the same transform.

## Development build

Build a matching native install with `tools/release/build_native_sdk.py`, then stage the RN consumer with `tools/release/native_package.py`. Publish one shared TypeScript package, `@mostorm/axiom-react-native`, and one platform package per target: `@mostorm/axiom-react-native-windows`, `-android`, `-ios`, and `-macos`. The platform package includes its adapter sources plus the pure Runtime named `axiom` (`axiom.dll`, `libaxiom.so`, `axiom.xcframework`, or `axiom.framework`); the shared package has no native binaries.

Windows has two required runtime layers: RNW builds the adapter as
`MostormAxiom.dll`, while the package carries the pure Runtime `axiom.dll` and
`axiom.lib`. Android similarly uses the JNI adapter
`libaxiom_android_jni.so` shared with the standalone Android view, with the pure `libaxiom.so`. The adapter and
Runtime are different binaries and are never substituted for one another.

The Windows development lane uses React Native 0.84.1, React 19.2.3 and RN Windows
0.84.0, selected by the user on 2026-11-02. Existing Apple/Android evidence remains
bound to React Native 0.83.10 / React 19.2.0 (RN macOS 0.83.0). The peer alternatives
allow those separate exact lanes; they do not establish arbitrary cross-version
combinations or requalify the other platforms. All hosts attach one opaque session
token to one `AxiomCanvasView`; the Controller and view share that session.

The [original RNW host report](../../docs/planning/sdk/react-native/evidence/2026-11-02-windows-rnw-physical-003/report.md)
predates the Windows input fixes. The [December acceptance record](../../docs/planning/sdk/evidence/20261213-sdk-inventory/acceptance.md)
covers continuous touch writing and zoom on RNW and the Android S65 checks.
The newer preview notification is listed separately.

This package is marked `qualification = NOT_QUALIFIED` until each platform has a real RN app build and physical input/lifecycle evidence.

macOS collects trackpad magnification and precise scroll events in the native
Canvas host, then delegates camera changes through generation-checked
`axiom_native_navigation` to the shared Runtime viewport owner. Pinch zoom uses
the event's view-local anchor and clamps the camera to 10%–300%. Two-finger
scroll pans the canvas (including momentum). It does not create document
Operations or History entries. The shared TypeScript Controller is unchanged.
The additive C/POD host record is size/ABI-versioned; values are borrowed only
for the synchronous owner-thread call. Unknown/stale/detached sessions and
malformed/non-finite navigation reject without changing the camera.

For local macOS physical tests, use a Release consumer with bundled JS/assets,
and load `main.jsbundle` from `Bundle.main`. A Debug consumer that loads an
HTTP URL still requires Metro. After changing a local staged-package symlink,
rerun `pod install` **from the consumer root** and inspect the Pods source paths:
they must point at the same staged package as its framework and resources.
Changing only a symlink does not update CocoaPods' resolved source paths.


## Current support boundary

The four native hosts implement pointer collection and separate Skia surfaces.
Programmatic text calls delegate to Runtime. **Native IME integration is not yet
implemented in these new RN hosts** (including the RNW host); focus, preedit,
candidate geometry and composition completion must be connected to the existing
text effect/fact protocol before text input is qualified. `text.finish()` may
reject or remain pending; successful close is never invented.

Initial targets: Android arm64-v8a/API 26, iOS arm64 and arm64 simulator/iOS 17,
macOS arm64/macOS 15, Windows x64. Android x86_64 has a build entry but is not
verified in this checkpoint. Other ABIs are not advertised as supported.

For Apple, staging automatically assembles device+simulator into
`native/apple/axiom.xcframework`; supply both installs. Set the consumer
Podfile deployment target to at least iOS 17. Staging rejects dirty source,
foreign revision/version/resources and modified native bytes. Each install must
come from `build_native_sdk.py` at the same clean commit.

Example (run at repository root after committing the source):

```sh
python3 tools/release/build_native_sdk.py --target macos-arm64 --build out/rn-sdk-macos --output out/rn-final/macos --offline
python3 tools/release/build_native_sdk.py --target ios-arm64 --build out/rn-sdk-ios-device --output out/rn-final/ios --offline
python3 tools/release/build_native_sdk.py --target ios-simulator-arm64 --build out/rn-sdk-ios-simulator --output out/rn-final/simulator --offline
python3 tools/release/native_package.py --common --output out/rn-final/common --revision "$(git rev-parse HEAD)"
python3 tools/release/native_package.py --platform macos --install macos-arm64=out/rn-final/macos --output out/rn-final/macos-package --revision "$(git rev-parse HEAD)"
python3 tools/release/native_package.py --platform ios --install ios-arm64=out/rn-final/ios --install ios-simulator-arm64=out/rn-final/simulator --output out/rn-final/ios-package --revision "$(git rev-parse HEAD)"
```

Android additionally needs the accepted NDK 27.2.12479018 (`--ndk <path>`).
Install the common package and exactly one platform package using
`npm install <absolute-package-path>`; source
`sdk/react-native` intentionally contains no native binaries and is not a
self-contained consumer package.

For local `file:` symlink development, add the staged package's real path to
Metro `watchFolders` and the app's `node_modules` to `resolver.nodeModulesPaths`.
On Apple Silicon simulator builds, request `ARCHS=arm64 ONLY_ACTIVE_ARCH=YES`;
the development XCFramework does not contain an x86_64 simulator slice. Set both
Podfile and the application target to iOS 17 or newer.

## Canvas fonts

Every attached canvas starts with Noto Sans Latin Regular and Excalifont
Regular. The clean Latin face is the initial creation font. For external
managed faces, deploy the matching font archive's `fonts/` directory and
provide a URL ending in `/` when creating the controller.

```ts
const controller = await createNativeController({
  fontAssetBaseURL: 'https://assets.example.com/axiom/',
});
// Once the native canvas attaches:
const faces = await controller.fonts.list();
const {fontId} = await controller.fonts.load('excalifont-noto', {
  onProgress: event => updateFontIndicator(event),
});
await controller.text.format({font: fontId});
```

A bundled asset reader can implement `fontAssetLoader(path, expectedBytes,
reportProgress)`. The SDK supplies the relative `fonts/...` path. Report
decoded bytes and a reliable decoded total or `null`. A platform fetch
implementation that buffers the response can report the final decoded count
in one event. Supply a streaming loader for incremental progress on those
hosts. The SDK checks the exact asset hash before binding.

After loading a snapshot and replaying saved Operations, call
`await controller.fonts.load({onProgress})` or `await controller.fonts.load()`
to restore only the faces in the document and their fallbacks. The result
includes bound IDs and per-ID failures. This covers 1.6.0 snapshots and
log-only drafts as well as 2.x documents imported with the official bytes.
Font availability is local to each controller. Loading leaves the document,
Undo and active formatting unchanged. Custom fonts continue to use
`controller.text.importFont(bytes, {fallback})` and the existing resource API.

## Shared Demo

```tsx
export {default} from '@mostorm/axiom-react-native/demo';
```

The same entry exports `AxiomDemo` and `AxiomDemoBoards` for existing consumers.
Source and host setup instructions live in `demos/react-native/` in the matching
Axiom checkout. Applications using their own UI can import the Controller and
`AxiomCanvasView` directly from `@mostorm/axiom-react-native`.

## Eraser controls

The brush tray and parameter panel show five dot sizes only for partial erase.
They correspond to 24, 40, 56, 72 and 80 logical pixels. Switching to whole-object
erase hides the size picker and preserves the selection. The Demo checks
`inkStrokeCount` for the active board and uses `await controller.clearInk()`.
The inline undo action is available only while this clear is the latest
document change. When mixing SDK versions, check
`(await controller.readBuildInfo()).features.clearInk === 1`.

## Observing pen acceleration on Android and Windows

The platform preview is a public, session-local capability. The subscription
below is a development addition after 2.2.0.123. Use matching JS and native
packages. Apple and Web have no corresponding preview object.

```ts
const preview = controller.windowsInkPreview ?? controller.androidInkPreview;
const stop = preview?.subscribe?.(({status, reason, recoveryCount, settings}) => {
  // Run synchronously. The shell also checks its selected tool and preset.
  updatePenTray({ready: status === 'ready', reason, recoveryCount, mode: settings?.brushMode});
});
// When the view changes controller or unmounts
stop?.();
```

Subscribe returns an idempotent unsubscribe function immediately. The controller
delivers the initial snapshot and changes to settings, status, reason or recovery
count on the JS event pump. All preview listeners on a controller share a read
about every 250 ms. A new subscription, a successful configure or explicit
`dispatchEvents()` requests an earlier sample. Transitions may coalesce.
A short outage can still increment the counter between two ready snapshots.
No observer means no background preview reads. No per-point events are sent.

The event and its settings are frozen. A ready host can still decline a
particular brush, gesture or contact. The Demo marks the active eligible pen
with a subtle green dot when ready and amber on a host fallback. Disabled,
unsupported, starting or detached hosts show no mark. `reason` is null in
normal states. A platform can report `deviceUnsupported`, `driverUnavailable`
or `presenterUnavailable`. If there is no attached Windows view, no host
command or a read error, the notification omits settings and reports
`detached`, `unsupported` with `hostUnsupported`, or `unavailable` with
`requestFailed` respectively. Normal sampling resumes automatically.
`read()` and `configure()` retain their existing rejection behavior.

Listener callbacks must return synchronously. A throw or Promise pauses
that listener and reports an error through `onError`. Explicit
`dispatchEvents()` resumes paused listeners. Preview observers share the
64-subscription limit. Unsubscribing or closing successfully suppresses
outstanding deliveries. Settings, counters and events stay out of document
history, sync and snapshots.

Android uses the same round-only brush defaults on compatible S65 devices.
It defaults to `region` and requests release on lift. Pass
`androidInkPreview: {refreshStrategy: 'surface'}` for a canvas-local preview.
Other devices keep EGL. See the
Android platform package for input and firmware constraints.

## Configuring the Windows Ink preview

### Product defaults

The Windows SDK enables InkPresenter by default for the round pen only. This includes
both `round-regular` and `round-handdrawn`. Finger, pen and mouse previews
follow the brush color, effective opacity and width. Finger strokes become
visible in Windows Ink once Axiom classifies the touch as writing. Two-finger
navigation stays with Axiom. Other brushes use the regular Skia preview.

By default, the Windows native host keeps an opaque Skia stroke preview for 250 ms
after the matching canonical presentation is acknowledged. Each stroke has
its own deadline. This covers the gap between a successful DXGI Present and
desktop composition. The hold does not delay document commits or presentation
receipts. A camera change, undo or erasure can end the hold early. Transparent
ink skips the hold to avoid darkening. The Windows Ink layer uses its own
`hideDelayMs` setting independently.

Round pens default to a Direct2D overlay with short visual prediction.
To compare system wet ink, wait for the previous handoff to finish, then
call `await controller.windowsInkPreview?.configure({roundComposition: 'inkPresenter'})`.
Use `'direct2d'` to switch back. Older hosts omit `roundComposition` from
the settings. Both modes preserve the measured stroke and undo history.

```ts
const controller = await createNativeController({});
// After AxiomCanvasView attaches
const state = await controller.windowsInkPreview?.read();
```

To start with acceleration disabled, pass
`{windowsInkPreview: {enabled: false}}` to `createNativeController` on Windows.
The controller can re-enable it later with `configure({enabled: true})`.

### Round pen preview

On Windows and Android, `roundSkiaPreview` is a separate session preference
for `round-regular` and `round-handdrawn`. It defaults to `true` in the SDK.
To let the accelerated layer draw a round pen alone, use
`await preview?.configure({roundSkiaPreview: false})`. Other brushes keep the
regular preview even with `brushMode: 'allInk'`. Unaccelerated input keeps
Skia. On Android the host waits for the S65 layer to display the stroke
before skipping duplicate frames. Older builds omit this setting.

The Android RN Demo inherits the SDK defaults for acceleration and Skia
preview. The Windows Demo starts with the switch off and uses
a 250 ms hold after presentation. The SDK selects a round pen of width 4 with
zero thinning at startup. The eraser starts in whole-object mode.
Use **诊断调试台 → 参数 → 笔迹预览 → 圆头笔 Skia 预览** to set the preference
independently of the current brush, preview color and acceleration switch.

### Demo calibration

Open **参数 → 笔迹加速** to compare brushes, custom paint and handoff timing.
The Demo uses the same public `configure()` method as a host. These overrides
are available in any build. Keep them out of product defaults. To return a
calibration session to the RNW defaults, reset every field explicitly.

```ts
await controller.windowsInkPreview?.configure({
  enabled: true, brushMode: 'round', color: 'brush', opacity: 'brush',
  showDelayMs: 0, hideAfter: 'presented', hideDelayMs: 0, roundSkiaPreview: true,
});
```

`allInk` previews persistent writing brushes with simplified Windows tips.
Laser, eraser and non-writing tools retain their existing paths. Set either
paint field to `'brush'` to follow the brush again. Opacity accepts 0–1.
Both delays accept integer milliseconds from 0 to 1000 and default to 0 in the SDK.
Use the sliders or numeric fields under **显示与隐藏**. The Windows Demo
starts with a 250 ms hide delay. Android region mode only uses the show delay.
`lift` starts the hide delay at release. The default `presented` starts it
after the corresponding document frame reaches the compositor. Contacts
sharing a visible InkPresenter layer also share its initial reveal.

Settings belong to the session. A patch preserves omitted values and never
edits the selected brush, document or History. Read `ready`, `disabled` or
`unavailable` from the result. A disabled or unavailable preview uses Skia.
Retry `BUSY` after the active stroke and handoff finish. Windows-specific
startup options on another platform reject with `UNSUPPORTED`.

## Diagnostics

The shared Demo exposes cache profiles under **菜单 → 诊断** on each platform.
In landscape the command opens the **诊断** tab in the Debug panel, alongside
**参数** and **绘图风格**.
Use `createNativeController({diagnostics: {cacheProfile: 'low'}})` to select
a profile in a consumer. After the view attaches, call
`await controller.diagnostics.readCacheProfile()` for its effective limits.
Use `await controller.diagnostics.readCacheUsage()` for the bytes charged to
the canonical and preview renderer budgets, returned as decimal strings.
The [diagnostics contract](../../docs/planning/sdk/diagnostic-cache-profiles.md)
describes the startup options and capability readback.

Under **参数 → 笔迹预览**, choose **跟随正式笔迹** (default) or **指定颜色**. The latter
provides a palette, custom color and opacity. Consumers can call
`await controller.diagnostics.setInkPreviewColor(null)` or pass normalized
RGBA. See the [live ink preview contract](../../docs/planning/sdk/js-v1-contract.md#live-ink-preview-color)
for the Runtime scope and host-preview behavior.

When `(await controller.readBuildInfo()).features.inkPreviewHold` is 1, use
`await controller.diagnostics.readInkPreviewHoldMs()` and
`await controller.diagnostics.setInkPreviewHoldMs(500)` to configure the
Skia hold. **正式笔迹上屏后停留** accepts 0–1000 whole milliseconds. The hold
starts when the committed stroke appears. Android and Apple hosts default
to zero. It is independent of native ink settings.

The Demo also offers `.axiom-debug` import and export when the host supplies
the corresponding `DemoFileHost` adapters. The bundled iOS Demo file adapter
provides both actions and handles shared files with the Web Demo.

## Session navigation

```js
await runtime.setCanvasBounds({width: 800});
await runtime.setPanConstraint({horizontal: false, vertical: true});
```

Both axes default to enabled. Pass both as true to unlock, and use
`setCanvasBounds({})` to remove navigation limits. See the
[navigation contract](../../docs/planning/sdk/viewport-navigation.md).
