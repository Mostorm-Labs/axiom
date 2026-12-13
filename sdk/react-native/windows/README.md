# React Native Windows 0.84.0 development binding

`AxiomModule.h` registers the `AxiomNative` control module on the RN UI dispatcher.
It is the RNW adapter DLL `MostormAxiom.dll`; it links the matching pure
Runtime `axiom.dll` (and `axiom.lib`) through the public C header. Both files
are required at application runtime and have different binary responsibilities.
`AxiomCanvasView` must host a child HWND below the Fabric component and feed
WM_POINTER batches to the C ABI; canonical and preview use D3D12/Skia providers.
Build and UI qualification require Windows/MSVC 19.51 with the locked SDK ABI.

The Windows consumer uses RN 0.84.1 / React 19.2.3 / Node 22. Its unpackaged
Fabric host needs app-local Windows App SDK initialization. The provider DLL is
named `MostormAxiom.dll` to match the C++/WinRT activation namespace; the pure
engine remains `axiom.dll`. The canvas HWND is placed above RNW's sibling
ContentIsland within its layout rectangle so native pointer input can reach it.
These integration fixes do not change the public C ABI or protocol. Drawing and
preview remain pending physical revalidation; SDK 0.4.3 remains NOT_QUALIFIED
until the release evidence contract is complete.

For the local Windows demo, generate the RNW `cpp-app` host with name and
namespace `AxiomRNPhysical`. Use [the demo entry point](../demo/windows/AxiomRNPhysical.cpp)
in its native project and re-export the shared Demo in `App.tsx`.

```tsx
export {default} from '@mostorm/axiom-react-native/demo';
```

The demo opens maximized with its native title bar hidden. Press Alt+F4 to
close it. The host registers the demo's file picker for PNG, JPEG, and WebP files
up to 16 MiB.

## Desktop annotation on Windows 11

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
$annotationTargets = (Resolve-Path sdk/react-native/demo/windows/AxiomDesktopAnnotation.targets).Path
msbuild $rnwSolution /t:AxiomRNPhysical /p:Configuration=Release /p:Platform=x64 "/p:ForceImportAfterCppTargets=$annotationTargets"
```

The targets place `AxiomAnnotation.exe` next to the RNW executable. Keep both
executables, the single `axiom.dll`, and the RNW runtime files and resources
together when distributing the unpackaged app. On the target PC, the
annotation executable uses the Windows .NET Framework 4.8.1 runtime.

## Canvas input

The Windows Demo uses Windows Ink for live round-pen strokes from a finger,
digitizer pen or mouse. InkPresenter collects samples on its own thread. The
Runtime decides which touch contacts are writing before the overlay shows
their strokes. A two-finger pan or pinch leaves no ink. The Axiom brush preview
and the Windows Ink overlay use the same measured samples. A shared Direct2D
layer draws round tips on the Ink thread. It briefly anticipates the moving
tip and retracts that extension on a pause, sharp turn, lift or cancellation.
Release commits one stroke
through the regular History path. By default, the overlay retires after the
matching canonical frame is presented.
Other tools and sessions where InkPresenter cannot initialize use the Skia
preview. `readBuildInfo().features.windowsRoundInk` reports whether the current
attachment initialized InkPresenter.

The **参数 → 笔迹加速** panel and `controller.windowsInkPreview` both use
the attached native session. Configure color, opacity, eligible brushes and
show/hide timing there. See the [shared Demo and SDK options](../README.md#configuring-the-windows-ink-preview).

Changing the base width in the brush tray keeps the round pen accelerated.
The preview always uses that width at the current zoom and display scale.
It approximates the final stroke, which can also vary with speed or pressure.
In **预览不透明度**, choose **跟随笔刷** to use brush alpha times opacity.
A custom opacity remains fixed until you switch it back. Skia preview
settings belong to a separate layer.

The RNW canvas forwards mouse hover and leave through the generation-checked
`axiom_native_hover` host call. It consumes view-local DIPs on the UI thread.
The shared Runtime owns placement previews, snapping, and alignment guides.
Select an image to open its crop controls in the Demo's properties panel.
