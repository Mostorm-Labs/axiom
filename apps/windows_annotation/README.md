# Axiom Windows screen annotation

The x64 app uses C# and WPF (.NET Framework 4.8.1) for a floating toolbar and the public Axiom Windows SDK for the live, transparent input canvas. It opens on the monitor under the cursor. The desktop stays visible, and the canvas receives pen and mouse input while annotation is active. The close button or Esc ends annotation. The session is temporary.

The toolbar contains color, round pen, fountain pen, marker, laser, object eraser, undo, redo, clear, export and exit, in that order. The laser fades and creates no undo entry. Clear removes all ink in one undoable action. Export saves a PNG of the active monitor with ink and hides the toolbar for the capture. Windows resolves the destination through the current user's Pictures folder, including folder redirection.

The toolbar follows the selected monitor's Windows scale and fits its current work area. The canvas tracks the monitor's physical bounds. If that monitor is disconnected, the app moves to the nearest remaining monitor. Committed strokes keep their pixel positions relative to the canvas origin. A smaller display clips strokes outside its bounds. PNG export reads the current physical bounds before capturing.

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

## Verify the Windows SDK integration

From an x64 Visual Studio developer shell in an interactive desktop session, run the external consumer test against the installed SDK. It briefly shows a small test window to check composition and input hit testing.

```powershell
cmake -S apps/windows_annotation/tests -B out/annotation-sdk-test -G Ninja -DCMAKE_BUILD_TYPE=Release -DAxiomSDK_DIR="$PWD/out/annotation-windows-sdk/lib/cmake/AxiomSDK"
cmake --build out/annotation-sdk-test
ctest --test-dir out/annotation-sdk-test --output-on-failure
```

The WPF regression test checks Windows hit testing after the canvas is raised and then switches tools after drawing. Run it against the built annotation app in an interactive desktop session.

```powershell
msbuild apps/windows_annotation/tests/ToolbarHitTest.csproj /p:AnnotationAppDir="$PWD/out/windows-annotation/Release"
./out/windows-annotation/toolbar-tests/Release/ToolbarHitTest.exe
```

Future Windows Ink experiments can attach at the SDK-owned native window. The WPF toolbar stays on the existing C ABI and continues to use the shared Axiom brush and history commands. Measure pen-to-display latency and the transition from live ink to committed strokes on Windows 11 pen hardware.
