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

The RNW canvas forwards mouse hover and leave through the generation-checked
`axiom_native_hover` host call. It consumes view-local DIPs on the UI thread.
The shared Runtime owns placement previews, snapping, and alignment guides.
Select an image to open its crop controls in the Demo's properties panel.
