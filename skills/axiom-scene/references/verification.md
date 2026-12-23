# Verification and integration

The schema in this skill is copied unchanged from `sdk/api/scene-json.schema.json` at Axiom revision `1c7ab804ea350bda6ef9f622a8a8c05bc547529e`. For other SDK revisions, compare the matching packaged schema and contract before use. The bundled example is a Scene JSON interchange file, not an `.axiom` project. Its three labels use English so the example's Noto Sans Latin default resource can render them.

From the repository root, with Node 22 and a draft-2020-12 JSON Schema validator such as `ajv-cli` plus `ajv` available:

```sh
npx --yes --package=ajv-cli --package=ajv ajv validate --spec=draft2020 -s skills/axiom-scene/references/scene-json.schema.json -d skills/axiom-scene/assets/login.axiom.json
node --test verification/scene_skill/login.test.mjs
python3 /Users/qing/.codex/skills/.system/skill-creator/scripts/quick_validate.py skills/axiom-scene
```

The Node test uses the repository's internal validator and a simulated source to exercise the #194 patch coordinator; this is local verification, not an SDK consumer entry point or proof of a real Runtime, UI, save/reopen or plugin. For an external consumer, use only public SDK methods. The skill validator command is specific to this development environment, requires PyYAML, and checks skill metadata, not semantics. For example, install PyYAML into a temporary directory and set PYTHONPATH to that directory; do not install the skill globally.

Integration scenario: open a disposable document whose default font matches the example; obtain `readSceneBasis()` and call `importSceneJson(scene,{basis})`, checking every result. Confirm three labeled shapes and two bound connectors render. Save via the host's real Axis path, close and reopen, and verify labels, shape edits and bindings. Move an unrelated shape in the host, export afresh, change only the specified text using its current object as `before`, then confirm the moved shape retains its position and bindings. Reopen and verify again. If a shape and its label are both intentionally moved, they are two separately committed root objects; inspect both results. Record SDK/build identity, host, rendering, durability and any failure; do not treat this procedure as already executed.

## Native regression and blind-test evidence

An independent blind author, given the skill and references without the example or existing tests, generated a different three-node login scene. The generated file's SHA-256 was `800679f616d1d9aa0fc500af427804c620edae9e0291e8670c4eb603f7e5a919`; schema and SDK validation passed. A disposable native Session imported eight objects, moved a shape and its independent label, observed the bound endpoint follow, and applied a fresh-basis text-only update; complete object comparisons preserved all other state. Its report identified the enum and font discovery gaps addressed by [scene authoring details](scene-authoring.md).

The following native probe uses this worktree's JS transport coordinator with a separately supplied, matching prebuilt Session host and creates a disposable in-memory document. It reads the programmatic font, changes interactive defaults to a second builtin font, verifies programmatic creation still selects the initial font and rejects a different expected font, imports the unchanged login fixture, checks all four port geometries and numerical routing/marker readback, then checks a moved binding and a text-only patch. It does not verify the appearance of all marker or routing styles or glyph coverage.

```sh
node verification/scene_skill/native_probe.mjs "$AXIOM_NATIVE_TRANSPORT_HOST"
node --test verification/scene_skill/login.test.mjs verification/sdk_js/scene_json_validation_test.mjs
```

The independent blind test used an earlier host reporting `2.5.0.0`, dirty `true`, source revision `d983cd0467fe1e161f6c09bec035a0368db1c0bd`; that host was built from uncommitted #194 changes and is historical evidence only.

On 2026-12-22 the current uncommitted skill and its unchanged login sample were retested against a newly built host from a separate clean clone of `1c7ab804ea350bda6ef9f622a8a8c05bc547529e`. Its actual `readBuildInfo()` reported `2.5.0.0`, build 0, platform `host`, `dirty:false`, and that full source revision. The host SHA-256 was `0f489af96ef9a98de005f2ae31b1153569321aef9b556fe6ff1828ffb74b881d`; sample SHA-256 was `2606f0cf7109bf428f0166dc41e47367e0d7fdb59f37b58d2e61df06467ee4a4`. The native probe passed, as did `verification/sdk_controller/programmatic_native_test.mjs`, the seven Node validation/patch tests, and AJV draft-2020 schema validation. The clean source's `git status --porcelain` was empty before and after the build; the untracked skill and tests are not part of that source revision.

The host was compiled in a fresh out-of-tree Release Ninja build on macOS arm64 with AppleClang 21.0.0. Semantic v2 host tools and runtime were resolved offline from the locked Store, core source dependencies were linked from the existing shared cache, and the accepted prebuilt macOS arm64 Metal Skia SDK was used. No dependency source rebuild was performed. For this local run, the isolated checkout, build log, environment facts and host are under `/tmp/axiom-196-clean-source-20261222` and `/tmp/axiom-196-clean-build-20261222`; these temporary paths are not release artifacts and may be removed by the system. The linker warned about ignored duplicate static libraries but exited successfully.

Reproduce with a fresh isolated checkout and empty build directory: link only the accepted core dependency checkouts into its ignored `.deps`, run `python3 tools/setup_build_environment.py --semantic --offline --status --facts-output <facts.json>` with Python 3.10 or newer, and configure CMake using the emitted `AXIOM_PROTOC` and `CMAKE_PREFIX_PATH` plus the accepted Skia root. This run used `-G Ninja -DCMAKE_BUILD_TYPE=Release -DCANVAS_BUILD_RENDER=ON -DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON -DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON -DCANVAS_RENDER_BUILD_TESTS=OFF -DAXIOM_BUILD_RUNTIME_QUALIFICATION=ON -DCANVAS_SKIA_SDK_ROOT=<accepted-skia-root>`, followed by `cmake --build <build-dir> --target axiom_native_transport_host -j 6`. From the skill worktree, run the two commands above with `AXIOM_NATIVE_TRANSPORT_HOST=<build-dir>/sdk/common/axiom_native_transport_host`; inspect the printed `buildInfo` and compare the entire source revision and dirty state before relying on the result.

Neither native probe nor blind test is evidence of the Web public facade, UI drag, visual glyph/rendering, plugin, Axis save/reopen, platform ABI, or cloud persistence. Plugin and persistence integration remain with #195.
