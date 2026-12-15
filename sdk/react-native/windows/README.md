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
The physical RNW run at `610b2c122` covered continuous finger writing,
rapid reversals and pinch zoom. The user confirmed stable preview after the
surface synchronization fix. The [acceptance record](../../../docs/planning/sdk/evidence/20261213-sdk-inventory/acceptance.md)
separates that run from the new status callback and from latency measurements.
The old 0.4.3 qualification record remains historical.

## Desktop annotation on Windows 11

The Windows Demo host and optional companion annotation project use the same
`axiom.dll`. See [RNW host setup](../../../demos/react-native/README.md#running-the-windows-demo)
for the entry point and MSBuild instructions.

The adapter owns HWND placement, input and the window regions reserved for
host controls. The optional native selection windows, panel artwork and icon
provider are compiled only when the Demo solution imports its targets.
The WPF debugging app remains a separate executable.

## Canvas input

The Windows Demo uses Windows Ink for live round-pen strokes from a finger,
digitizer pen or mouse. InkPresenter collects samples on its own thread. The
Runtime decides which touch contacts are writing before the overlay shows
their strokes. A two-finger pan or pinch leaves no ink. The Axiom brush preview
and the Windows Ink overlay use the same measured samples. By default, a shared
Direct2D layer draws round tips on InkDesktopHost. Pending moves share a refresh
interval, and contact boundaries expedite drawing. The independent input
callback can deliver points during composition. The layer briefly anticipates the moving
tip and retracts that extension on a pause, sharp turn, lift or cancellation.
Release commits one stroke
through the regular History path. By default, the overlay retires after the
matching canonical frame is presented.
Other tools and sessions where InkPresenter cannot initialize use the Skia
preview. `readBuildInfo().features.windowsRoundInk` reports whether the current
attachment initialized InkPresenter.

The **参数 → 笔迹加速** panel and `controller.windowsInkPreview` both use
the attached native session. Use **圆头笔合成方式** to switch between
**Direct2D** and **系统 InkPresenter** after the last stroke has settled.
The Skia preference and handoff timing carry over. Configure color, opacity, eligible brushes and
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
