# Axiom React Native Demo

## Preparing a host

The [host projects](hosts) share [one board UI](example.tsx). Each native host is
a standard React Native app with an independent dependency lock. Run commands
from the repository root with Python 3.12+, Node 22.14+ and npm. Use a machine
with the target platform toolchain. Windows can substitute `py -3.12` for
`python3.12`.

```sh
python3.12 demos/react-native/prepare.py android
```

Choose `android`, `ios`, `macos`, `windows` or `web`. The four native hosts
accept one of these SDK sources.

| Input | What appears in the Demo |
| --- | --- |
| Default | The version from [sdk/version.json](../../sdk/version.json), resolved via your existing `@mostorm` npm configuration. The Demo UI is the version in that release |
| `--packages DIR` | A matching `DIR/rn-common` and `DIR/rn-<platform>` pair from SDK packaging. The preparer checks build, revision and file hashes |
| `--native-install DIR` | Current checkout UI, JS and adapter, plus the matching native install from [build_native_sdk.py](../../tools/release/build_native_sdk.py). iOS needs the device and simulator directories, each passed with this option. Android accepts one or both ABIs |

A local development build accepts worktree changes at the same HEAD.
Rebuild the native install after changing native code. Rerun preparation
after changing the shared UI or adapter. Development packages are private.
The release packaging gates still require clean, matching source revisions.

For example, to preview UI changes on Apple platforms before publishing,
use the existing native install directories produced from this checkout.
Run only the command for the host you want.

```sh
python3.12 demos/react-native/prepare.py macos --native-install out/demo-installs/macos-arm64
python3.12 demos/react-native/prepare.py ios \
  --native-install out/demo-installs/ios-arm64 \
  --native-install out/demo-installs/ios-simulator-arm64
```

Open the corresponding Xcode workspace below and build Release. Preparing
the host again without a source option switches it back to the npm release.

The prepared `vendor` directory is managed by the script. `npm ci` installs
actual copies of the packages and replaces the host's `node_modules`.
Do not edit generated dependencies. Use `--offline` to use the local npm
cache. CocoaPods, Gradle and other toolchains have their own caches.
Use `--stage-only` to prepare the native package pair without installing it.

### Shared Demo

All four native entry points register the same public component. An external
app can also use this single-line entry in its own `App.tsx`.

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

The comment bubble at the end of the drawing toolbar places a local marker.
Click the bubble again to remove it. The compact tool grid has the same action.
Host comments remain read-only. The Web host supports inserting and removing
a YouTube player through **诊断 → 媒体工具**. Hosts without a player disable
this action. Neither overlay is saved into the board.

The Demo accepts optional `files` callbacks. `pickImage()` returns image bytes
and the PNG, JPEG, or WebP MIME type, or `null` on cancellation.
`shareImage(filename, bytes)` saves or shares an image with the platform's
file UI. The iOS Demo module supplies both callbacks. The Windows sample
supplies an image picker and a save-file dialog for exported PNG or JPEG bytes.
Other RN hosts can provide their own callbacks.
The relevant buttons are enabled when the host provides the capability.

The Windows editor has an internal `WindowsEditorOverlaySlot` seam for an
optional in-canvas input. Its call site is in `AxiomDemo`, inside the existing
Windows chrome provider; an integration may pass its own child there without
moving the canvas or the controller. With no child it mounts nothing. The slot
is centered on the bottom controls when there is room and moves above a
bottom-docked tray or when the row is too narrow. Its width follows the
available space and current dock edge, and it yields to dragging and open tool,
selection, diagnostic, file and Live surfaces. Its
`ChromePanel` registers the eventual input area with the Windows canvas cutout.
The child owns its focus and submission behavior; this seam does not add an SDK
or public Demo API.

### Choosing tools in a narrow window

[Compact controls](src/compact-chrome.tsx) follow the NearHub Canvas editor
study in `canvas.pen` (03-editor, WK9TF). Android, iOS and touch-first RN Web
use them in portrait. RN Web and macOS also use them when the available
width is below 820 layout units. iPhone keeps the compact controls in both
orientations. The open panel scrolls independently of the canvas.

- Tap the title to rename the board. Use **…** at the upper left to switch
  boards, open pages and view history, or choose **设置**. The right corner
  contains the diagnostic console and Share. Share requires a host sharing flow.
- Tap the nib for five widths, scrollable pens and eraser, and a fixed ink
  control. The down arrow keeps the drawing tool active. The check mark switches
  to pan. Each pen remembers its width. Selecting a compact ink color applies
  it to subsequent pen choices in that tray.
- **更多工具** opens the tool grid. When objects are selected, the first row
  opens their commands. **详细参数** opens the same inspector as the console.

In wider landscape views the phone controls give way to the full toolbars.
The lower-left zoom menu holds viewport actions that do not fit next to
the brush tray. Page navigation is at the lower right.

On Windows, the tool tray starts at the left edge when there is no saved
position. Drag the dotted handle to dock it at any edge. Tap
that handle to edit shortcuts: remove a shortcut with its minus button, or
open **更多** and tap or drag a tool into the tray. Dragging onto a shortcut
replaces it. Up to eight shortcuts can be pinned. Drag the separator beside
the pens to change how many are shown; tools that do not fit remain available
under **更多**. A small window temporarily moves the tray to the bottom and
restores the chosen edge when space returns. Undo and redo stack below a
side-docked tray and remain horizontal beside a horizontal tray. The handle
also supports arrow keys and accessibility actions. The Windows pen artwork follows the editable
`02 · 编辑器` ED-001 tray: complete 56-point slots turn with the dock, selected
pens rise toward the canvas, and the nib and ink mark follow each brush's saved
color. Windows opens RN Windows dialogs.

### Mouse drawing

On the canvas, each brush uses the tray glyph angled down and left. The cursor
hotspot follows the nib, the marker's chisel edge or the laser dot. Both
eraser modes use the same eraser glyph with the hotspot on its leading edge. The Web demos use SVG cursors. Native views receive a tinted
32 × 32 bitmap when the brush changes. UIKit uses its monochrome pointer shape.

After editing brush paths in `demos/shared/demo-controls.mjs`, run
`node verification/sdk_js/generate_demo_cursor_masks.mjs` with the verification
dependencies installed. Set `CHROME_EXECUTABLE` to use a local copy of Chrome.
Then run `node verification/sdk_js/verify_brush_cursors.mjs <demo-origin>` to
check the two staged Web demos.

### Editor settings

The React Native and Web demos use **… → 设置** in both layouts.

- **偏好** sets the starting style and sketch colors for new boards. Standard
  starts with the round pen at width 4. Sketch starts with the pencil at width 2.
  An explicit choice in the new-board dialog applies once. Ink palettes are
  shared across boards. The console's **绘图风格** controls subsequent objects
  on the current board only.
- **外观** switches the paper, ink and interface between light and dark together.
  Toolbar corners and the overlay material on supported wide layouts stay independent.
  **… → 背景** previews the selected base color and the default ink. Apply uses the
  visible base alone to choose a theme, with dark UI at or below 50% luma.
  For saturated colors that stay on the same side after HSL reflection, switching
  themes adds an undoable paper edit. Switching back restores the original color.
- **关于** reads the running SDK version and build number from `readBuildInfo()`.

Settings are local to each Demo host. Restoring a board keeps its contents
independent of the new-board defaults.

## Running the React Native Web Demo

RN Web, Android, iOS, macOS and Windows render the shared `example.tsx`.
The main toolbar, brush tray and selection menu use the same layout
metrics. The touch layout uses 44 dp on Android, 44 points on iPad and
44 CSS pixels in touch-first browsers. Desktop controls size to the measured window.
The browser calls the installed WASM SDK.
Android, iOS, macOS and Windows load their native SDKs and retain their native surfaces.

Use Python 3 and Node.js 22 or newer. Install the UI dependencies from the repository root.

```sh
npm ci --prefix demos/react-native/hosts/web
```

Set `AXIOM_WEB_SDK_DIR` to the `js` directory of an installed standard Web SDK with
matching JS, WASM and resources. Set `AXIOM_DEMO_TLS_CERT` and
`AXIOM_DEMO_TLS_KEY` to a development certificate and key for the LAN address.
Keep the private key outside the site directory. Start the preview from
the repository root.

```sh
npm run preview --prefix demos/react-native/hosts/web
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
node demos/react-native/hosts/web/build.mjs "$AXIOM_WEB_SDK_DIR" out/rn-web-demo/site
python3 demos/web/serve.py \
  --directory out/rn-web-demo/site --host 0.0.0.0 --port 4511 \
  --tls-cert "$AXIOM_DEMO_TLS_CERT" --tls-key "$AXIOM_DEMO_TLS_KEY"
```

For an optional pthread SDK build, use the static site command with
`serve.py --cross-origin-isolated`.

## Running the Android Demo

Use JDK 17, Android SDK 36 and NDK 27.2.12479018. The [Gradle project](hosts/android/android/settings.gradle)
uses the same application ID `com.axiomsdkconsumer` and default arm64 ABI on
ordinary Android and S65. To build the current checkout with the locked SDKs
already in the Store, choose a fresh install directory and run the following.

```sh
python3.12 tools/release/build_native_sdk.py --offline --target android-arm64-v8a \
  --ndk "$ANDROID_HOME/ndk/27.2.12479018" --build out/demo-native/android \
  --output out/demo-installs/android-arm64-v8a
python3.12 demos/react-native/prepare.py android --native-install out/demo-installs/android-arm64-v8a
cd demos/react-native/hosts/android/android
./gradlew :app:assembleRelease :app:assembleReleaseAndroidTest
```

For an installed SDK pair, start at the `cd` command after preparation.
The standalone APK is `app/build/outputs/apk/release/app-release.apk`.
The default local Demo uses AGP's debug signing configuration, including for
the bundled Release variant. To update an existing installation made with
another standard Android debug key, set `AXIOM_DEMO_DEBUG_KEYSTORE` to its
absolute path before running Gradle. Keep keys outside the checkout.
For an already paired wireless device, run `adb connect <host>:<port>` with
the address shown under Wireless debugging. Use `adb devices -l` to
identify the target. An emulator's guest address may map to a localhost
port. When several devices are connected, pass the exact serial for
every command and use the same signing certificate for an update.

```sh
adb -s "$SERIAL" install -r app/build/outputs/apk/release/app-release.apk
adb -s "$SERIAL" shell am start -W -n com.axiomsdkconsumer/.MainActivity
```

[Input verification](../../verification/sdk_controller/android/README.md)
uses the test APK and restarts its own test session.

### Canvas resolution on Android and Windows

Open **诊断调试台 → 画布分辨率** to compare the actual render size with the
canvas display area, both in pixels. Both Demos start each new session at a
1080p ceiling. Choose 720p, 900p, 1080p, 1440p, 2160p or **原生** (native).
To use another ceiling, enter an integer from 240 to 4320 and submit or
leave the field. Finish any active stroke before applying a change.

The limit fits both canvas layers inside a 16:9 box, rotated in portrait,
without upscaling. For example, a 2560 × 1600 canvas renders at 1728 × 1080
at the default setting. Window resizes retain the limit. The logical view,
camera, touch coordinates, document and undo history stay independent of it.

### Skia preview timing on all hosts

Open **参数 → 笔迹预览 → 正式笔迹上屏后停留**. Drag the slider or enter an
integer from 0 to 1000 ms. The preview of an opaque stroke stays visible
for this interval after the canvas presents the stroke. Zero hides it at
handoff. Transparent strokes skip the hold. The Windows native view defaults
to 250 ms. Android, iOS, iPadOS and Web default to 0 ms. Changes stay in the
current session, independent of platform acceleration and preview tint.

### Round pen Skia preview on Android and Windows

Open **诊断调试台 → 参数 → 笔迹预览**. The **圆头笔 Skia 预览** switch follows
the preview color controls when the host exposes `roundSkiaPreview`. The
preference starts on in the Android Demo and off in the Windows Demo.
Changing it leaves acceleration, brush selection and preview paint unchanged.
Turning it off skips duplicate round pen preview only when native preview takes
over. Ordinary input and other brushes keep their Skia preview.

### Native ink timing on Android and Windows

Under **笔迹加速 → 显示与隐藏**, use the sliders or enter whole milliseconds
from 0 to 1000 for **落笔后显示延时** and **隐藏前停留**. The latter counts
from the selected event (presentation or lift). Both demos initially show
the preview immediately. Windows starts with a 250 ms hold and Android
starts with 0 ms. Android **局部直刷** applies only the show delay. Switching
back to **画板内刷新** restores the hide controls. These values are independent
of the shared Skia preview hold.

## Running the Android Demo on S65

Open **参数 → 笔迹加速** in the Android Demo. New boards and diagnostic
imports start with **朗国笔迹加速** enabled, **局部直刷** (`region`) selected
and **圆头笔 Skia 预览** on. The SDK starts with a size 4 round pen, zero thinning
and the object eraser selected for the first eraser action.
The adapter checks for compatible S65 firmware. Skia continues drawing
alongside the accelerated layer unless you turn off the round pen preview.
The panel offers custom paint, timing and experimental preview for other
persistent writing brushes for calibration. As on RNW, a partial update
preserves earlier overrides in the same session. Set `androidInkPreview: {enabled: false}`
on Android or `windowsInkPreview: {enabled: false}` on Windows to opt out.

On S65, the experimental **局部直刷** mode takes over the display for each eligible stroke.
It requests release at lift and preserves the hide settings for a later
return to **画板内刷新** (`surface`). Test only with saved work on a dedicated display.
Firmware failure can leave the display frozen.

See the [Android package](../../sdk/react-native-android/README.md) for the public
options and [device checks](../../verification/sdk_rn_xbh_demo/README.md)
for the setup and acceptance procedure.

## Running the iPad Demo

Use macOS, Xcode 26+ and CocoaPods. The same app supports iPhone and iPad.
The [iOS target](hosts/ios/ios/AxiomSdkConsumer.xcodeproj/project.pbxproj)
includes the scene delegate, file picker, share sheet, diagnostic file
support and glass controls. Preparation builds the app icon from the shared
SVG and copies the external fonts and their notices into the app.

```sh
python3.12 demos/react-native/prepare.py ios
open demos/react-native/hosts/ios/ios/AxiomSdkConsumer.xcworkspace
```

Choose the AxiomSdkConsumer scheme and an arm64 Simulator. For a device,
choose your own signing team and a suitable bundle ID locally. Use Release
for bundled JS, or run `npm start` from `hosts/ios` for a Debug session.
A connected, unlocked development device can also install an already signed app.

```sh
xcrun devicectl device install app --device <device> <path-to-app>
xcrun devicectl device process launch --device <device> <bundle-id>
```

## Running the macOS Demo

Use macOS 15+ on Apple silicon, Xcode and CocoaPods.

```sh
python3.12 demos/react-native/prepare.py macos
open demos/react-native/hosts/macos/macos/AxiomSdkConsumer.xcworkspace
```

Choose the AxiomSdkConsumer scheme, My Mac and Release. npm distributes
a flat framework. Preparation restores its versioned directory and symlinks
in the installed copy before CocoaPods embeds it. The SDK archive is unchanged.

## Running the Windows Demo

The [RNW solution](hosts/windows/windows/AxiomRNPhysical.sln) and
[application entry](hosts/windows/AxiomRNPhysical.cpp) are included.
Use an x64 Visual Studio developer PowerShell with MSVC v145, the
Windows 10.0.26100.0 SDK, RN 0.84.1 and RNW 0.84.0. RNW autolinking also
requires PowerShell 7 to be discoverable by the React Native Windows CLI.

```powershell
py -3.12 demos/react-native/prepare.py windows
./demos/react-native/hosts/windows/build.ps1
```

The [build script](hosts/windows/build.ps1) runs RNW autolinking, restores
NuGet packages and imports [AxiomDemo.targets](hosts/windows/AxiomDemo.targets).
Run `AxiomRNPhysical.exe` from its output directory alongside the DLLs
and bundle. Debug builds use `-Configuration Debug` and Metro from the
Windows host directory.

The demo opens maximized with its native title bar hidden. Press Alt+F4 to
close it. The host registers the demo's file picker for PNG, JPEG, and WebP files
up to 16 MiB.

### Desktop annotation on Windows 11

Launch `AxiomAnnotation.exe` from the same folder as `AxiomRNPhysical.exe`.
It opens the transparent desktop canvas and floating toolbar in a separate
process with its own temporary document. Exit from the toolbar or press Esc.
Both executables load the same `axiom.dll` from the app directory.

For the companion app, install the .NET Framework 4.8.1 developer pack.
Use a matching SDK with both the native Controller and the Windows C exports.

```powershell
./demos/react-native/hosts/windows/build.ps1 -WithAnnotation
```

This single import includes the Demo targets above and builds the
[WPF debugging app](../../apps/windows_annotation/README.md).
The targets place `AxiomAnnotation.exe` next to the RNW executable. Keep both
executables, the single `axiom.dll`, and the RNW runtime files and resources
together when distributing the unpackaged app. On the target PC, the
annotation executable uses the Windows .NET Framework 4.8.1 runtime.
