# Axiom Windows screen annotation

This is Axiom's standalone WPF debugging app. Keep it available for Windows SDK
regression tests even when a product implements its own annotation experience.
It can also run beside the [RNW Demo](../../demos/react-native/README.md#desktop-annotation-on-windows-11)
using the same installed SDK. Neither build needs a product checkout.

The x64 app uses C# and WPF (.NET Framework 4.8.1) for a floating toolbar and the public Axiom Windows SDK for the live, transparent input canvas. It opens on the monitor under the cursor. The desktop stays visible, and the canvas receives pen, touch and mouse input while annotation is active. The close button or Esc ends annotation. The session is temporary.

The toolbar offers six colors, a marker and a round pen. The laser pointer and object eraser sit beside the writing tools, followed by undo, redo, clear, export and exit. New sessions start with a red round pen. The marker draws a translucent 13.2-DIP line with flat ends. The round pen draws a solid 6.6-DIP line with rounded ends. The laser fades and creates no undo entry. Clear removes all ink in one undoable action. Export saves a PNG of the active monitor with ink and hides the toolbar for the capture. Windows resolves the destination through the current user's Pictures folder, including folder redirection.

The toolbar follows the selected monitor's Windows scale and fits its current work area. The canvas tracks the monitor's physical bounds. If that monitor is disconnected, the app moves to the nearest remaining monitor. Committed strokes keep their pixel positions relative to the canvas origin. A smaller display clips strokes outside its bounds. PNG export reads the current physical bounds before capturing.

The annotation view stays fixed to the screen. Touch contacts use the active annotation tool. Wheel input leaves the view unchanged.

## Windows Ink preview

The desktop app opens with `{"windowsAnnotationOverlay":true}`. The SDK
automatically tries Windows Ink for the two round pen presets.
Windows Ink collects input on its own thread. The same Direct2D overlay used
by child canvases draws the round pen with the Axiom brush color and opacity.
The temporary tip retracts on a pause, sharp turn or lift. On release the host
queues only the measured points for Axiom,
which records the stroke in History. The preview stays visible through composition
and the release hold that follows. The next stroke can begin during that handoff.
The default hold is zero. Set the
`AXIOM_WINDOWS_INK_RELEASE_HOLD_MS` environment variable before launch to an
integer between 0 and 1000. With 0, the preview retires as soon as the committed
frame is composed.

Axiom handles the marker, laser and eraser and provides the fallback if InkPresenter
is unavailable. Windows Ink reserves touch for drawing while the round pen is
selected. The blue Delegated Ink comparison remains an explicit
SDK test option named `windowsAnnotationNativeInk`.

## Distribute with RNW

Launch `AxiomAnnotation.exe` from the RNW app folder to open a temporary desktop
annotation session. Both executables load the same `axiom.dll`. The
[RNW build instructions](../../sdk/react-native/windows/README.md#desktop-annotation-on-windows-11)
build the annotation executable with `CopyAxiomSdk=false` so the app directory
uses the Windows RNW package's engine.

## Build and run standalone

Use the Windows SDK package containing the `windowsAnnotationOverlay` feature. From a configured Windows Release build that uses the repository's locked Semantic and Skia packages, enable `AXIOM_BUILD_WINDOWS_SDK`, build `axiom_sdk`, and install the `AxiomSDK` component. Then use MSBuild from Visual Studio with the .NET Framework 4.8.1 targeting pack.

```powershell
$windowsSdkBuild = 'out/windows-sdk-build' # Use your configured native SDK build directory.
cmake --build $windowsSdkBuild --target axiom_sdk
cmake --install $windowsSdkBuild --component AxiomSDK --prefix out/annotation-windows-sdk
msbuild apps/windows_annotation/AxiomAnnotation.csproj /p:Configuration=Release /p:AxiomSdkDir="$PWD/out/annotation-windows-sdk"
./out/windows-annotation/Release/AxiomAnnotation.exe
```

The app uses the Windows SDK C ABI through P/Invoke. Keep `axiom.dll` and `icudtl.dat` alongside the executable. Keep the SDK's license files for redistribution. The WPF project has no NuGet packages.

For a Windows x64 native development SDK built with
`tools/release/build_native_sdk.py`, pass its install directory as
`AxiomSdkDir` in the same MSBuild command. The build stages the DLL and ICU
data from that install.

## Verify the Windows SDK integration

From an x64 Visual Studio developer shell in an interactive desktop session, run the external consumer test against the installed SDK. It briefly shows a small test window to check composition and input hit testing.
The test also verifies that two-finger drags, pinches, and wheel input keep the annotation camera fixed.

```powershell
cmake -S apps/windows_annotation/tests -B out/annotation-sdk-test -G Ninja -DCMAKE_BUILD_TYPE=Release -DAxiomSDK_DIR="$PWD/out/annotation-windows-sdk/lib/cmake/AxiomSDK"
cmake --build out/annotation-sdk-test
ctest --test-dir out/annotation-sdk-test --output-on-failure
```

The WPF regression test checks the exit outline, the six color choices and
Windows hit testing after the canvas is raised. It injects system pen input,
checks that the marker waits for Axiom's owner thread and measures its committed
width and flat ends. It also samples the round pen through release with the
owner thread paused and through presentation after it resumes.
Run it against the built annotation app in an interactive desktop session.

```powershell
msbuild apps/windows_annotation/tests/ToolbarHitTest.csproj /p:AnnotationAppDir="$PWD/out/windows-annotation/Release"
./out/windows-annotation/toolbar-tests/Release/ToolbarHitTest.exe
```

The InkPresenter SDK tests suspend the Axiom owner thread while injecting pen
and touch input. They check that consecutive strokes appear, the default preview
stays visible during the suspension, and the release-only test modes clear on
release. The tests also check commit order, undo and clear.
Use Windows 11 pen hardware to measure physical pen-to-display latency.
