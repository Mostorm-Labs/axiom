# Axiom Windows WPF demo

This Windows x64 desktop demo uses WPF for the toolbars and menus. The Axiom
Windows SDK owns the child canvas window, input, document, and history. The build
reads the shared Demo icons and palettes from `demos/shared/demo-controls.mjs`.

Build with the .NET 7 Desktop SDK, Node.js, and the installed x64 Axiom Windows
SDK. For a local SDK, follow the [Windows annotation build](../windows_annotation/README.md)
through the `AxiomSDK` installation step, or use the Windows x64 native
development SDK install from `tools/release/build_native_sdk.py`. Use the same
package for the DLL and its runtime assets.

```powershell
dotnet build apps/windows_wpf_demo/AxiomWpfDemo.csproj -c Release "-p:AxiomSdkDir=$PWD/out/wpf-windows-sdk"
./out/windows-wpf-demo/Release/net7.0-windows/AxiomWpfDemo.exe
```

Choose a shape and drag on the canvas to create it. Double-click the shape to
edit its text. Press Esc to leave the text editor and access the floating
styling and action menus. Start a stroke or selection gesture on the canvas to
dismiss an open menu.
