# Scene JSON #194 local verification

This is local development evidence, not a release qualification. At the time
of verification, branch `scene-json-194` contained uncommitted #194 changes on
#193 commit `d983cd0467fe1e161f6c09bec035a0368db1c0bd`; the tested local SDK
identified itself as `2.5.0.0` and dirty. No GitHub mutation or publication was
performed during verification.

The supported subset and its limits, resource policy, owner-bound basis,
conflict and partial-batch recovery are in `sdk/api/scene-json.md`; the
versioned schema is `sdk/api/scene-json.schema.json`. Unsupported objects and
unrepresentable state reject, rather than being omitted. In particular, this
candidate does not handle nested objects, images, arbitrary rich-text formats,
non-round or erased strokes, or non-translation shape/text imports. New root
objects append in input order; existing unrelated objects retain their order.
Each item commits independently, not as one batch transaction.

Native Session and portable-controller verification used the existing local
`out/programmatic-193` build and accepted prebuilt dependencies:

```sh
cmake --build out/programmatic-193 --target axiom_native_transport_host axiom_ink_v2_runtime_tests axiom_programmatic_shape_tests axiom_erase_exact_canonical_runtime_tests axiom_ink_v2_native_session_tests -j 5
ctest --test-dir out/programmatic-193 -R '^(InkV2Runtime|ProgrammaticShape|G5EraseExactCanonicalRuntime|InkV2NativeSession)$' --output-on-failure
node verification/sdk_controller/programmatic_native_test.mjs out/programmatic-193/sdk/common/axiom_native_transport_host
node --test verification/sdk_controller/transport_test.mjs verification/sdk_js/scene_json_validation_test.mjs
python3 -m unittest tools.release.tests.test_consumer_package tools.release.tests.test_native_package
python3 tools/check_runtime_boundaries.py --root .
python3 tools/check_runtime_abi_manifest.py --root .
```

All four named native tests, the real native Session controller test, 19 Node
tests, 31 package tests, the Runtime boundary checker and C ABI manifest passed.
The native test exercises shape/text/stroke/connector export into another real
Session, identical reimport, user-edit conflict, stale and foreign basis,
add/update/delete, connector rebind, a partially committed batch and recovery,
and rejecting an erased stroke rather than exporting incomplete content.
TypeScript strict checking of `verification/sdk_js/api_types_test.mts` passed.
AJV draft-2020 validation accepted the schema and example.

The matching Web/WASM build was rebuilt from this worktree using the locked
Web Semantic SDK and prebuilt Skia; Chrome 159 headless/WebGL2 passed 79
checks with the JS wrapper, WASM and resources from the same build. The
Axis probe at `out/programmatic-193/axis-probe/axis-probe.mjs` is the locally
bundled read-only copy described in `programmatic-canvas-193-verification.md`.
It imports the three-node example and native round stroke, exports and reimports,
checks duplicate ID, dangling reference, unknown version, stale basis and user
edit conflict, then saves and reopens an imported bound flow via IndexedDB and
Axis bundle. It verifies text and node editing, connector binding, ink erase and
undo, and canonical stroke readback after reopening. The result and reproducible
command are:

```sh
EM_CONFIG='/Users/qing/Desktop/sources/git/deps/axiom/darwin-arm64/emsdk/.emscripten' cmake --build out/programmatic-193-web --target axiom_js_runtime -j 5
AXIOM_193_AXIS_BUNDLE="$PWD/out/programmatic-193/axis-probe/axis-probe.mjs" AXIOM_193_SCREENSHOT="$PWD/out/programmatic-193-web/scene-194-ink.png" AXIOM_193_FLOW_SCREENSHOT="$PWD/out/programmatic-193-web/scene-194-flow.png" node verification/sdk_js/verify_browser.mjs out/programmatic-193-web/sdk/web '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' out/programmatic-193-web/scene-194-browser.json programmatic-ink
```

The flow screenshot shows the Axis-reopened imported scene; its SHA-256 is
`4f4048eb5d30dd652c7fa02bbc57669b45982f35bfa764852ea07f4250054981`.
The matching WASM SHA-256 is
`5269d37dcdb02e339c686211ccded12ce9388a26196e4f99cc930009723deef0`.
`npm pack --dry-run` showed the Scene JSON module, schema and contract in the
Web package. The browser log includes a transient exact-cache preparation
message followed by successful presentation.

Windows DLL exports/install, HWND/WPF, iOS, Android and other platform ABI or
packaging were not executed. These results do not claim physical input, GPU
qualification, cloud acknowledgement or durable storage beyond the exercised
Axis IndexedDB journal/checkpoint path. Generated files under `out/` are ignored
local evidence and are not release artifacts.
