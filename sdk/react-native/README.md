# @mostorm/axiom-react-native (2.2.0 package)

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

The Windows RNW/Fabric app has been built and launched on a physical Windows
machine, with Controller state and working toolbar buttons. Canvas input Z order
was corrected after the user reported no ink/preview; drawing after that correction
still requires physical revalidation. See the [Windows report](../../docs/planning/sdk/react-native/evidence/2026-11-02-windows-rnw-physical-003/report.md).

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
After the canvas attaches, the application reads its own TTF/OTF file bytes
and calls `controller.text.importFont(bytes, {fallback})` on each board that
uses the face. Use the returned `fontId` for `text.setCreationDefaults` or
`text.format`. The fallback argument is optional and uses an ID returned by
an earlier import. Reopen a saved board by supplying the same bytes and
fallback configuration after restore. The separate `axiom-font-assets.zip`
contains the fonts used by the Demo. Pass `files.readFont(relativePath)`
to the shared Demo to load them from the application's chosen storage.

Install the common package and exactly one platform package using
`npm install <absolute-package-path>`; source
`sdk/react-native` intentionally contains no native binaries and is not a
self-contained consumer package.

For local `file:` symlink development, add the staged package's real path to
Metro `watchFolders` and the app's `node_modules` to `resolver.nodeModulesPaths`.
On Apple Silicon simulator builds, request `ARCHS=arm64 ONLY_ACTIVE_ARCH=YES`;
the development XCFramework does not contain an x86_64 simulator slice. Set both
Podfile and the application target to iOS 17 or newer.

## Shared Demo

All four RN hosts can use the same `App.tsx`.

```tsx
export {default} from '@mostorm/axiom-react-native/demo';
```

Use the named `AxiomDemo` component from the same entry point to put the Demo
controls around an existing `NativeController`. Pass the controller,
`error`, and `setError` from the host. Mount one canvas per controller and let
the host own the controller's lifetime.

The Demo shows the controller's document as a single page. Hosts can pass
`comments` with an ID, title, and `[x, y]` point in world coordinates for
each comment on that page. The comments stay owned by the host. The Demo reads
Section entries and minimap bounds from the controller. The editable board name
belongs to the Demo session.

The Demo accepts optional `files` callbacks. `pickImage()` returns image bytes
and the PNG, JPEG, or WebP MIME type, or `null` on cancellation.
`shareImage(filename, bytes)` saves or shares an image with the platform's
file UI. The iOS Demo module supplies both callbacks. The Windows sample
supplies the image picker. Other RN hosts can provide their own callbacks.
The relevant buttons are enabled when the host provides the capability.

Windows keeps the primary and selection controls in fixed bands around its
native canvas window. The shared menus open in RN Windows dialogs.
Android and iPad use the same floating toolbars in landscape when the app
viewport is at least 820 layout units wide. Portrait and narrower windows
keep the compact controls. The toolbars overlay the canvas.
Swipe the bottom tray for additional brushes. Tap the active brush again
to set its width. Each brush remembers its width for the session. Changing
the tray's ink color shares its RGB across subsequent brush choices.
The lower-left zoom menu holds viewport actions that do not fit next to
the brush tray. Page navigation is at the lower right.

## Running the React Native Web Demo

RN Web, Android, iPad and Windows render the shared `example.tsx`.
The main toolbar, brush tray and selection menu use the same layout
metrics. The touch layout uses 44 dp on Android, 44 points on iPad and
44 CSS pixels in touch-first browsers. Desktop controls size to the measured window.
The browser calls the installed WASM SDK.
Android, iPad and Windows load their native SDKs and retain their native surfaces.

Install the UI dependencies once from the repository root.

```sh
npm ci --prefix sdk/react-native/demo/web
```

Set `AXIOM_WEB_SDK_DIR` to the `js` directory of an installed standard Web SDK with
matching JS, WASM and resources. Set `AXIOM_DEMO_TLS_CERT` and
`AXIOM_DEMO_TLS_KEY` to a development certificate and key for the LAN address.
Keep the private key outside the site directory. Start the preview from
the repository root.

```sh
npm run preview --prefix sdk/react-native/demo/web
```

Open `https://<LAN-address>:4512/rn-web.html`. Set `AXIOM_RN_WEB_PORT` to
use another port. The browser may require trusting the development
certificate for that address. The preview stages the SDK once at startup.
Successful changes to imported TSX or JavaScript rebuild the UI bundle and
reload open tabs. Reloading starts a fresh Demo board session. The standalone
HTML SDK Demo is also available at `/example.html`.

With the verification workspace installed (`npm ci --prefix verification`),
run the Chrome checks and capture the main toolbar, brush width menu and
selection states at desktop, landscape tablet and phone sizes.

```sh
node verification/sdk_js/verify_react_native_demo_web.mjs \
  https://<LAN-address>:4512/rn-web.html out/rn-web-demo/screenshots
```

The static site build is also available for testing a fixed UI bundle.

```sh
node sdk/react-native/demo/web/build.mjs "$AXIOM_WEB_SDK_DIR" out/rn-web-demo/site
python3 verification/sdk_web_external/consumer/serve.py \
  --directory out/rn-web-demo/site --host 0.0.0.0 --port 4511 \
  --tls-cert "$AXIOM_DEMO_TLS_CERT" --tls-key "$AXIOM_DEMO_TLS_KEY"
```

For an optional pthread SDK build, use the static site command with
`serve.py --cross-origin-isolated`.

## Configuring the Windows Ink preview

### Product defaults

The Windows SDK enables InkPresenter by default for the round pen only. This includes
both `round-regular` and `round-handdrawn`. Finger, pen and mouse previews
follow the brush color, effective opacity and width. Finger strokes become
visible in Windows Ink once Axiom classifies the touch as writing. Two-finger
navigation stays with Axiom. Other brushes use the regular Skia preview.
The round-tip overlay shares the Windows child canvas renderer. Its short
visual prediction stays out of the input stream and the committed stroke.

```ts
const controller = await createNativeController({});
// After AxiomCanvasView attaches
const state = await controller.windowsInkPreview?.read();
```

To start with acceleration disabled, pass
`{windowsInkPreview: {enabled: false}}` to `createNativeController` on Windows.
The controller can re-enable it later with `configure({enabled: true})`.

### Demo calibration

Open **参数 → 笔迹加速** to compare brushes, custom paint and handoff timing.
The Demo uses the same public `configure()` method as a host. These overrides
are available in any build. Keep them out of product defaults. To return a
calibration session to the RNW defaults, reset every field explicitly.

```ts
await controller.windowsInkPreview?.configure({
  enabled: true, brushMode: 'round', color: 'brush', opacity: 'brush',
  showDelayMs: 0, hideAfter: 'presented', hideDelayMs: 0,
});
```

`allInk` previews persistent writing brushes with simplified Windows tips.
Laser, eraser and non-writing tools retain their existing paths. Set either
paint field to `'brush'` to follow the brush again. Opacity accepts 0–1.
Both delays accept integer milliseconds from 0 to 250 and default to 0.
`lift` starts the hide delay at release. The default `presented` starts it
after the corresponding document frame reaches the compositor. Contacts
sharing a visible InkPresenter layer also share its initial reveal.

Settings belong to the session. A patch preserves omitted values and never
edits the selected brush, document or History. Read `ready`, `disabled` or
`unavailable` from the result. A disabled or unavailable preview uses Skia.
Retry `BUSY` after the active stroke and handoff finish. Windows-specific
startup options on another platform reject with `UNSUPPORTED`.

## Running the Android Demo on S65

Use the shared Demo entry and the application's existing Android package ID.
The Android SDK adapter automatically checks for a compatible S65 firmware.
Open **参数 → 笔迹加速** in the shared Demo. By default the
preview accelerates only the two round pen presets, follows their color,
effective opacity and width, and waits for the Axiom frame after lift.
The panel offers custom paint, timing and experimental preview for other
persistent writing brushes for calibration. As on RNW, a partial update
preserves earlier overrides in the same session. Set `androidInkPreview: {enabled: false}`
on Android or `windowsInkPreview: {enabled: false}` on Windows to opt out.

On S65, **刷新策略** defaults to **画板内刷新** (`surface`). The experimental
**局部直刷** (`region`) takes over the display for each eligible stroke.
It requests release at lift and preserves the hide settings for a later
return to **画板内刷新**. Test only with saved work on a dedicated display.
Firmware failure can leave the display frozen.

See the [Android package](../react-native-android/README.md) for the public
options and [device checks](../../verification/sdk_rn_xbh_demo/README.md)
for the setup and acceptance procedure.

## Running the iPad Demo

Use an external React Native 0.83.10 iOS consumer with a UIKit scene and matching
staged common and iOS packages. Use the shared Demo entry in the consumer's `App.tsx`.
Add `demo/ios/AxiomDemoFiles.mm` to the application target's Compile Sources.
To enable text at board open, extract `axiom-font-assets.zip` into the
Demo application's `AxiomDemoFonts` folder resource and preserve its layout.
Link the iOS system library `libz.tbd` for the Demo's gzip diagnostic files.
This Demo module opens Files for PNG, JPEG and WebP imports and the iPad share
sheet for exported images. Its import picker accepts files up to 32 MB.

Add `demo/ios/AxiomDemoGlass.mm` to the same application target with Xcode 26 or
later to enable the system Liquid Glass material on iPadOS 26 and later. The
landscape toolbars use it by default. The **菜单 → 毛玻璃工具栏** switch restores
the solid surfaces and saves the preference on the device.

Before building, populate the consumer target's `AppIcon` asset set from the
same SVG that supplies the Web Demo favicon. Run this from the repository root
with the path to the asset catalog included in the consumer application target.

```sh
swift sdk/react-native/demo/ios/stage_app_icon.swift assets/demo/icon.svg \
  /path/to/consumer/ios/AxiomSdkConsumer/Images.xcassets
```

The script renders a 1024×1024 opaque iOS icon. To change both Demo icons,
replace `assets/demo/icon.svg`, run the command again, and rebuild. The
matching macOS artwork is stored in `assets/demo/icon.icns`.

Build the consumer in Release configuration with a development signing team and
iPad in the target's supported device families. Release bundles JavaScript and
assets into the app. Install it on a paired iPad with Developer Mode enabled.

```sh
xcrun devicectl device install app --device <iPad> <path-to-app>
xcrun devicectl device process launch --device <iPad> <bundle-id>
```

Unlock the iPad before launching. The Demo's keyboard dialog places text and
applies formatting through the existing Controller text session. The canvas host
continues to use its existing drawing and touch adapter.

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

The Demo also offers `.axiom-debug` import and export when the host supplies
the corresponding `DemoFileHost` adapters. The bundled iOS Demo file adapter
provides both actions and handles shared files with the Web Demo.
