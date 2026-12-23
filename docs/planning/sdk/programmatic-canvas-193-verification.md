# Programmatic canvas #193: local verification

This is local development evidence for [#193](https://github.com/Mostorm-Labs/axiom/issues/193), whose parent is [#184](https://github.com/Mostorm-Labs/axiom/issues/184). It is not a release qualification. The worktree branch is `i-ll-generate-a`, based on `b50709eb54eb6049ec5739fe364f78d89b2953c8`; the locally checked `origin/main` resolves to the same revision. The build reports SDK `2.4.0.0`, revision `b50709e`, dirty. No commit, tag, push, issue comment, or PR was made.

## Boundary and capability inventory

The Web facade and the portable native controller use the same private Session vocabulary. New commands use the editing Runtime, existing semantic operation engine and history, and return the operation ID and Runtime-local commit stamp where a commit occurred. Selection and text-session ownership remain in the Runtime; the wrapper must not finish an unrelated editor before these calls. The host owns local storage, image bytes, resource restoration, synchronization, and durability acknowledgement. A Runtime receipt does not mean a frame was presented, an Axis write completed, or a cloud acknowledgement arrived.

| Capability | Current implementation and evidence | Qualification boundary |
| --- | --- | --- |
| Round ink and partial erase | `submitStroke` accepts explicit round-brush settings and sampled document positions/time/pressure. `erasePath` uses the existing canonical partial-erase and history logic. Native and Web tests exercise rabbit, erase, no-hit, rejection, undo and redo. | Other brush presets still use the interactive input path; this API rejects them. Laser remains transient and interaction-driven. |
| Shape, text, connector | `createShape` creates five native shape types; text creation/update uses native rich text. Existing `createConnector` binds IDs; the browser test moves a node, updates text and rewires. | Text replacement is whole-object and preserves the first run's style; it is not a rich-text range editor. |
| Query and ID operations | Query, world transform, appearance patch, same-parent front/back order, grouping and deletion run on the canonical owner. Browser and native tests cover successful operations and history; tests reject stale, invalid and conflicting inputs. | Query uses the current scene projection and rejects results over 4096 instead of truncating. Deletion rejects selected targets or implicit cascade. Grouping rejects selected targets. Batch IDs must satisfy the documented hierarchy and eligibility restrictions. Conflicting editor/interaction work can return `BUSY`. |
| Sticky, image, table | `createSticky({..., preserveSelection:true})` does not select or open an editor; style/transform operate by ID. Image replacement, sticky text and table cell text updates by ID have native and Web evidence. Image bytes, sticky text, table cells and the bound flowchart survive an Axis bundle round trip and remain editable. | Table update uses available font layout and rejects when glyph/layout resources are unavailable. Existing sticky creation defaults retain their earlier behavior unless `preserveSelection` is requested. |
| Vector path | The browser creates and reads a native path and verifies non-background pixels in the SDK PNG export. | The new programmatic ink is native ink, not a path approximation. Separate VectorPath live-canvas presentation and other-platform export were not qualified by this test. |
| View and temporary tools | Existing pan, zoom and fit are view operations. The laser is transient. | Neither is evidence of a persisted document mutation. |

Primary implementation: `runtime/interaction/src/canvas_editing_runtime.cpp`, `canvas_partial_erase.cpp`, `canvas_appearance.cpp`, `canvas_table.cpp` and `canvas_section_commands.cpp`; admission and DTO adaptation: `runtime/composition/src/canvas_runtime_connector_sticky.cpp`, `canvas_runtime_image.cpp`, `sdk/common/session.cpp`; public bindings: `sdk/web/axiom.mjs`, `sdk/web/axiom.d.mts`, `sdk/api/internal/transport.mjs`, `sdk/api/axiom.d.mts`. Consumer rules and argument limits are in `sdk/web/README.md` and `sdk/native/host_contract.md`. Pending CPU work now permits owner-thread reads of committed resource list/bytes/token/receipt, while resource writes remain blocked.

## Reproduction and results

Dependencies came from the accepted local Skia SDK and Semantic SDK Store. The installed Emscripten was `/Users/qing/Desktop/sources/git/deps/axiom/darwin-arm64/emsdk`, version 6.0.6, matching the locked Web Semantic runtime. The offline check `python3 tools/setup_build_environment.py --semantic --target web-wasm32 --offline --status` passed without network or a source dependency rebuild.

Native tests, using the existing `out/programmatic-193` configured Release build:

```sh
cmake --build out/programmatic-193 --target axiom_ink_v2_runtime_tests axiom_programmatic_shape_tests axiom_erase_exact_canonical_runtime_tests axiom_ink_v2_native_session_tests axiom_native_transport_host -j 5
ctest --test-dir out/programmatic-193 -R '^(InkV2Runtime|ProgrammaticShape|G5EraseExactCanonicalRuntime|InkV2NativeSession)$' --output-on-failure
node verification/sdk_controller/programmatic_native_test.mjs out/programmatic-193/sdk/common/axiom_native_transport_host
node --test verification/sdk_controller/transport_test.mjs
npm_config_cache="$PWD/out/programmatic-193/npm-cache" npx --yes --package typescript@5.8.3 tsc --noEmit --strict --target es2022 --module nodenext --moduleResolution nodenext verification/sdk_js/api_types_test.mts
python3 -m unittest tools.release.tests.test_consumer_package tools.release.tests.test_native_package
```

The four native test targets passed; the portable controller to real native Session test passed without input simulation; 14 controller tests and 31 package-script unit tests passed; the TypeScript check passed. These do not establish Windows DLL, Android or Apple product packaging or platform ABI qualification.

The browser test builds `axiom_js_runtime` from the same worktree and uses its matching `axiom.mjs`, declarations, WASM and resources:

```sh
EM_CONFIG='/Users/qing/Desktop/sources/git/deps/axiom/darwin-arm64/emsdk/.emscripten' cmake --build out/programmatic-193-web --target axiom_js_runtime -j 5
AXIOM_193_AXIS_BUNDLE="$PWD/out/programmatic-193/axis-probe/axis-probe.mjs" \
AXIOM_193_SCREENSHOT="$PWD/out/programmatic-193-web/rabbit-web.png" \
AXIOM_193_FLOW_SCREENSHOT="$PWD/out/programmatic-193-web/flow-web.png" \
node verification/sdk_js/verify_browser.mjs out/programmatic-193-web/sdk/web '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' out/programmatic-193-web/programmatic-browser.json programmatic-ink
```

The Axis bundle above was built locally with esbuild 0.25.12 from a copy under `out/programmatic-193/axis-probe/src` of NearHub Canvas `packages/axis` at revision `610abe058173e1110cf3eb36f8942f281c811563`; the product checkout was read only. The probe entry exports `DocumentSession`, `IndexedDbStorageAdapter`, `exportDocumentBundle`, `importDocumentBundle`, and `restoreImageResources`. Chrome 159 headless/WebGL2 passed 59 checks, including IndexedDB journal/checkpoint, operation custody release, bundle import, image-byte restore, reopened flowchart, image, sticky and table edits and subsequent local durability. Result and artifact hashes are in `out/programmatic-193-web/programmatic-browser.json`; screenshots are `out/programmatic-193-web/rabbit-web.png` and `out/programmatic-193-web/flow-web.png`. The Chrome log contains an initial `exact cache preparation pending` presentation message followed by a successful later frame; the screenshots show the produced frames.

To recreate that local Axis probe from the same checkout revision, without
writing to the product checkout:

```sh
mkdir -p out/programmatic-193/axis-probe/src
cp -R '/Users/qing/orca/workspaces/NearHub-Canvas/canvas-top-left/NearHub-Canvas/packages/axis/src/.' out/programmatic-193/axis-probe/src/
cat > out/programmatic-193/axis-probe/entry.ts <<'PROBE'
export { DocumentSession } from './src/session/DocumentSession';
export { IndexedDbStorageAdapter } from './src/adapters/IndexedDbStorageAdapter';
export { exportDocumentBundle, importDocumentBundle } from './src/bundle/bundleManager';
export { restoreImageResources } from './src/bridge/imageResources';
PROBE
npm_config_cache="$PWD/out/programmatic-193/npm-cache" npx --yes --package esbuild@0.25.12 esbuild out/programmatic-193/axis-probe/entry.ts --bundle --format=esm --platform=browser --outfile=out/programmatic-193/axis-probe/axis-probe.mjs
```

The separate `AXIOM_CPU_PENDING_ERASE=ON`, `AXIOM_ENABLE_FRAME_TIMING=ON` build passed `ctest --test-dir out/programmatic-193-pending -R ^CpuPendingStatus$ --output-on-failure`. It verifies that committed resource reads remain available while pending work exists and that resource writes are still rejected. Generated files under `out/` are local and ignored, not release artifacts. No LAN demo was started.
