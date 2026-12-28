# W20 template and script verification

Use the [public profile](../../sdk/web/README.md#rectangle-templates-and-scoped-scripts)
on a single clean revision. The two live instances are in separate documents.
Each has a real W18 definition, source, instance, mapping and creation Operation.
The template is an input value and theme selects its authored RGBA. This test
does not claim multiple definitions in one owner or a W19 variable graph.

## Owner and decoder

Configure isolated native and Emscripten Release test builds with Semantic,
Protobuf, Render, Skia headless and BUILD_TESTING enabled. Use the locked
target runtimes, host protoc and Skia SDKs. Keep Node as the Web emulator.

```sh
for build in "$NATIVE" "$WEB"; do
  cmake --build "$build" --parallel 1 --target axiom_w17_session axiom_w19_session axiom_w20_session
  ctest --test-dir "$build" -j1 --output-on-failure --no-tests=error -R '^W(17Session|19UnifiedThemeSession|20TemplateSession)$'
done
cmake --build "$NATIVE" --parallel 1 --target merge_component_reservation_session axiom_ink_v2_native_session_tests
ctest --test-dir "$NATIVE" -j1 --no-tests=error --output-on-failure -R '^(merge_component_reservation_session|InkV2NativeSession)$'
```

W20TemplateSession sends Session JSON directly on a raster surface. It checks
both colors, script limits behind the JS boundary, stale generation, explicit
equal SET, clear, zero opacity and checkpoint reopen. It accesses no private
editor, fixture hook or mutable document. This executable is never installed.

## Installed consumers

Use a private writable TMPDIR. Build the macOS arm64 Native install with
`tools/release/build_native_sdk.py` and the optimized Web install with
`axiom_js_runtime` and CMake install. Disable tests and developer components
for delivery. Keep the installed Web factory, worker modules, WASM, declarations
and resources together. For offline Chrome, stage only the matching installed
js directory, w20-cases.json, guest.mjs, scenario.mjs, browser.mjs and the
same checkout's tools/release/chrome_probe.mjs. Keep the script paths below.
Verify the SDK file list and hashes before mounting the test input read-only.

```sh
REV=$(git rev-parse HEAD)
node verification/w20/native.mjs "$SDK_NATIVE/lib/axiom.framework/axiom" "$REV"
tsc --noEmit --strict --target es2022 --module nodenext verification/w20/consumer.mts
# Only in the sandboxed W14 offline Linux arm64 guest, UID 1000
node verification/w20/guest.mjs /test/js /test/w20-cases.json "$REV" /opt/google/chrome/chrome
```

Both consumers compare creation and edit stamps with three nonempty Operation
packets and release them. Verify initial red and blue, source opacity 1, only
the red override 0.25, matching IDs on reopen, and identical recaptures.
Rejections include foreign owners, document and attachment, mismatched receipt
IDs and stamps, forbidden commands and targets, budget, range, revoked read and
write permission, stale regrant and replay, and unavailable history on reopen.
Generation, undo/redo and pending publication counts are checked around each
rejection. The script rejection group also compares complete checkpoints.
Native flushes the snapshot bytes to a temporary file. Web uses origin-private
storage and checks WebGL2 contexts and five PNG samples. Restore metadata is
retained by the test host. No check simulates crash recovery, reports a durable
Data status or establishes network acknowledgement.
