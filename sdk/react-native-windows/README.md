# `@mostorm/axiom-react-native-windows`

Private local Demo input. Use [same-checkout preparation](../../demos/react-native/README.md). These packages are no longer published.

Windows RNW adapter package. Install it together with
`@mostorm/axiom-react-native`; this package contains the RNW/Fabric adapter and
the pure Runtime pair `MostormAxiom.dll` and `axiom.dll` at application build
time. `MostormAxiom.dll` is the WinRT activation/adapter binary; `axiom.dll`
is the shared C ABI Runtime and is not interchangeable with the adapter.

The SDK attempts Windows Ink automatically on round pens. Pass
`windowsInkPreview: {enabled: false}` to opt out. After 2.2.0.123 use
`controller.windowsInkPreview?.subscribe(event => updateTray(event.status))`
and keep the returned unsubscribe function for unmount. The common package
documents settings, recovery counts and callback lifetime. Host readiness
does not imply that the current pointer or tool qualifies.
