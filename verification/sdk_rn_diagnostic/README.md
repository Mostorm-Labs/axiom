# iPad Diagnostic Demo

The iPad development app adds **菜单 → 诊断**. It saves and opens the same
`.axiom-debug` files as the [Web Diagnostic Demo](../sdk_web_diagnostic/README.md).
Import and cache changes prepare a new canvas, validate the snapshot and
resources, and restore the viewport before replacing the current board. The
new session starts its own undo history. The private file module reads matching
bundled fonts from `AxiomAssets.bundle` and handles gzip Snapshot payloads.

Start with the [iPad Demo consumer](../../sdk/react-native/README.md#running-the-ipad-demo)
and its matching local iOS and common packages. Keep the packages in a
private development staging directory. Use the existing device and simulator
CMake build directories configured by `tools/release/build_native_sdk.py`
with the locked Semantic and Skia dependencies.

1. Reconfigure both iOS build directories with
   `-DAXIOM_BUILD_RN_DIAGNOSTIC_DEMO=ON` and build `axiom_native`. Create a local
   XCFramework from the two `sdk/native/axiom.framework` build outputs and use
   it in the consumer's private iOS package. Keep the matching assets and
   adapter from the same source and dependencies. The diagnostic variant
   blocks the normal SDK install.
2. Copy this `App.tsx` to `diagnostic/App.tsx` in the app, and copy
   `board-file.mjs` and `board-file.d.mts` to its `sdk_web_diagnostic/`
   directory. Re-export the host in the app's `App.tsx` with
   `export {default} from './diagnostic/App';`.
3. Use the current `demo/ios/AxiomDemoFiles.mm` and shared `example.tsx` in the
   consumer. Build a development-signed Release app so the RN code is bundled
   for device testing.

The Demo uses the ordinary Controller's snapshot and resource calls. Its
private iOS startup option configures the Runtime cache before binding the
canvas. The normal SDK build rejects that option.
