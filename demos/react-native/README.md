# Axiom React Native Demo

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

See the [Android package](../../sdk/react-native-android/README.md) for the public
options and [device checks](../../verification/sdk_rn_xbh_demo/README.md)
for the setup and acceptance procedure.

## Running the iPad Demo

Use an external React Native 0.83.10 iOS consumer with a UIKit scene and matching
staged common and iOS packages. Use the shared Demo entry in the consumer's `App.tsx`.
Add `demos/react-native/hosts/ios/AxiomDemoFiles.mm` to the application target's Compile Sources.
To enable text at board open, extract `axiom-font-assets.zip` into the
Demo application's `AxiomDemoFonts` folder resource and preserve its layout.
Link the iOS system library `libz.tbd` for the Demo's gzip diagnostic files.
This Demo module opens Files for PNG, JPEG and WebP imports and the iPad share
sheet for exported images. Its import picker accepts files up to 32 MB.

Add `demos/react-native/hosts/ios/AxiomDemoGlass.mm` to the same application target with Xcode 26 or
later to enable the system Liquid Glass material on iPadOS 26 and later. The
landscape toolbars use it by default. The **菜单 → 毛玻璃工具栏** switch restores
the solid surfaces and saves the preference on the device.

Before building, populate the consumer target's `AppIcon` asset set from the
same SVG that supplies the Web Demo favicon. Run this from the repository root
with the path to the asset catalog included in the consumer application target.

```sh
swift demos/react-native/hosts/ios/stage_app_icon.swift demos/assets/icon.svg \
  /path/to/consumer/ios/AxiomSdkConsumer/Images.xcassets
```

The script renders a 1024×1024 opaque iOS icon. To change both Demo icons,
replace `demos/assets/icon.svg`, run the command again, and rebuild. The
matching macOS artwork is stored in `demos/assets/icon.icns`.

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

## Running the Windows Demo

For the local Windows demo, generate the RNW `cpp-app` host with name and
namespace `AxiomRNPhysical`. Use [the demo entry point](hosts/windows/AxiomRNPhysical.cpp)
in its native project and re-export the shared Demo in `App.tsx`.

```tsx
export {default} from '@mostorm/axiom-react-native/demo';
```

The demo opens maximized with its native title bar hidden. Press Alt+F4 to
close it. The host registers the demo's file picker for PNG, JPEG, and WebP files
up to 16 MiB.

For the native selection windows, toolbar edges and icon provider, import
[AxiomDemo.targets](hosts/windows/AxiomDemo.targets) from the matching checkout.
The Demo app needs `@react-native-windows/codegen` 0.84.0 in its `node_modules`.
If dependencies are hoisted, set `/p:AxiomDemoCodegen` to the full path to that
package's `bin.js`. From the repository root, set `$rnwSolution` to the generated
solution and use a Visual Studio developer shell.

```powershell
$demoTargets = (Resolve-Path demos/react-native/hosts/windows/AxiomDemo.targets).Path
msbuild $rnwSolution /t:AxiomRNPhysical /p:Configuration=Release /p:Platform=x64 "/p:ForceImportAfterCppTargets=$demoTargets"
```

The target generates the popup in the build's intermediate directory. Without
this import the shared Demo uses React Native panels in canvas window cutouts.
The platform SDK builds without the Demo checkout.

### Desktop annotation on Windows 11

Launch `AxiomAnnotation.exe` from the same folder as `AxiomRNPhysical.exe`.
It opens the transparent desktop canvas and floating toolbar in a separate
process with its own temporary document. Exit from the toolbar or press Esc.
Both executables load the same `axiom.dll` from the app directory.

Stage the Windows RNW package from the matching `AxiomNative` install produced
by a Release x64 build of `axiom_native`. This Windows build exports both the
native Controller and Windows SDK C entry points. Install the .NET Framework
4.8.1 developer pack on the build machine. To include the annotation
executable, import the companion targets when building the generated RNW
project. From the repository root in a Visual Studio developer shell, set
`$rnwSolution` to the generated solution path and run the following command.

```powershell
$annotationTargets = (Resolve-Path demos/react-native/hosts/windows/AxiomDesktopAnnotation.targets).Path
msbuild $rnwSolution /t:AxiomRNPhysical /p:Configuration=Release /p:Platform=x64 "/p:ForceImportAfterCppTargets=$annotationTargets"
```

This single import includes the Demo targets above and builds the
[WPF debugging app](../../apps/windows_annotation/README.md).
The targets place `AxiomAnnotation.exe` next to the RNW executable. Keep both
executables, the single `axiom.dll`, and the RNW runtime files and resources
together when distributing the unpackaged app. On the target PC, the
annotation executable uses the Windows .NET Framework 4.8.1 runtime.
