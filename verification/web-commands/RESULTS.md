# W1 Web commands: compatibility and verification

W0 baseline `95caf0ad6f006af6800c8af7c4d6f33025e17d88`; W0 contract
`0.1.0` and `verification/command-contract/cases.json` remain unchanged.
The Web root exports `createWebCommandClient`, its public types, and a
host-supplied Controller route. Runtime remains the sole document, Operation,
selection and History owner. No native CLI, MCP, network server or new semantic
schema is required by the Web client.

| Concern | Web mapping and limits |
| --- | --- |
| W0 Live | `live_read`, `live_import`, `live_patch`, `live_patch_atomic`, `live_screenshot` map to the matching Controller calls. `batch` is patch convenience. The generated W0 schema projection checks target, basis and outer values; SDK Scene validation adds stricter semantic checks. Web additionally rejects unrecognized request fields. |
| C1 draft | C1's MCP descriptor advertises arbitrary change items, but its handler validates action and before/after; W0 requires object items. Draft patch is atomic and permits ordered repeated IDs; Live patch rejects duplicate IDs and may partially commit. Draft revision and Live basis have different owners and cannot be substituted. File tools and isolated draft rendering are not Web commands. |
| P0 Live | P0 advertises `z.any()` for basis/scene and arbitrary change items. Web requires the W0 object shapes and validates Scene JSON. Both require the complete fresh read basis, consume it on a dispatched write, fence concurrent calls, and never replay unknown writes. Web screenshot returns owned PNG bytes rather than RPC base64. |
| P1 | Latest locally available integrated branch `4a79a7922decfc804553915eaea5e818b4ca4e8c`; candidate policy `PAIRING-CONTRACT.md`: verified device identity, separate board grant and exact current route, rechecked for every dispatch. Web delegates the policy to a trusted host callback; it implements no pairing, authenticated transport, persistent revocation or remote security boundary. |
| C2 | Latest locally visible `native-mcp-c2-live` snapshot `9e6b10203c61ce19cd6e49666b92b1d704a99600`: Registry has authenticated connection, staged activation, route selection and policy rechecks; its shared-owner and trusted TLS candidates have separate test evidence and an opt-in build seam. Web offers direct in-process registration, not that Registry, supervisor or transport. C2 also has session/select operations absent here. Exact final C2 response and capability mapping remain open; its tests were not rerun here and no C2 worktree was changed. |
| Data | A Runtime receipt is not presentation, disk or Axis acknowledgement. Image bytes and DTOs are owned copies. An unknown result requires fresh read and deliberate reconciliation; read does not prove an older admission stopped. |

W1 does not expose draft file commands or claim Windows, Android, iOS, P1 TLS,
C2 transport, persistence, real input or production qualification. C3 should
compare the final C2 public registry/error contract and capability negotiation,
qualify the actual authenticated host grants and revocation races on each
platform, and define whether adapter rejections should preserve known SDK errors
rather than conservatively report an unknown post-dispatch write.

## Reproduction and results


On macOS arm64, the implementation was built from clean commit
`e177b58213f4a13fd523e1527ef10d97a5f80f1c`; this evidence-only follow-up
changes no tested implementation or test code. The build reports SDK
`2.8.0.0`, Build 0, `dirty=false`. Chrome was `159.0.8154.113`. The matching
WASM SHA-256 is `a70c905d90009e646c1ed1cc2718aae1ada90e6196172edc7b01e4758ee723f3`;
the root JS hash is `277bc719e1685cf0263d6b9ce103e731b195e9aea889b8d99f84619a50625648`,
and the declaration hash is `b6681f6354e311149eda54aab6e98ae18291b288d2713739a0ae57c0e31a28b2`.
Semantic Web target and host protoc resolved from the locked Store with
`--offline` and no network. The build used the accepted Web Skia SDK, the
shared lightweight dependencies, Emscripten 6.0.6 and Release configuration.
No dependency was rebuilt. A short-lived test HTTP server and Chrome debugging
endpoint bound only `127.0.0.1`; no interactive Demo server was started.

- `browser.test.mjs` passed against that real SDK, Controller and WASM. It
  read/exported Scene JSON; imported and incrementally patched; atomically
  added and undid a shape; checked two same-name targets and documents; decoded
  a 255 × 106 PNG with 13,170 colored pixels; and observed real `STALE` and
  `CONFLICT` from the SDK. The adapter conservatively reports a thrown dispatched
  write as unknown. A real first Operation committed before a later text item
  failed: the Runtime returned one applied commit, failed index 1 with
  `REJECTED`/`unknown`, and `remainingFrom: 2`.
- Permission revocation used a host callback and an injected restricted
  Controller; capability absence used an injected Controller without the
  optional method. A test wrapper deliberately lost a response after a real
  Runtime write, then checked fresh readback and that a retry without a read
  was not dispatched. This is fault injection, not a real network disconnect.
  The simulated W0 vector test additionally checks a reported partial/unknown
  result, in-flight fencing, input copies and connection supersession.
- Existing isolated browser Controller verification passed 17 checks. The
  existing real CPU Worker verification passed 18 checks, reporting two
  Workers, one job and one terminal result. Both checked the clean build
  revision and version. The shared first shape is also used by C1's W0 draft
  vector; C1's complete corpus and existing CTest suite passed 10/10 using the
  same prebuilt Native SDK described in W0 `RESULTS.md`, not a newly built
  W1 Native SDK. Its isolated render-session test remains simulated.
- W0 generation check, nine Web/source tests, strict positive/negative TS
  checks (including a consumer outside the repository), and 56 version,
  consumer, native-package and preview-package unit tests passed. Seven W0
  package/signature fixture tests passed. Web Demo staging and `npm pack
  --dry-run` passed; the pack includes both new internal modules, and an
  earlier 2.7.0 SDK still stages without them. These are packaging checks,
  not npm publication or qualification of native binaries.

Example commands (set paths to the same-version local toolchain and SDK Store;
use `tools/link_shared_deps.py` first when sharing the lightweight cache):

```sh
python3 tools/setup_build_environment.py --semantic --target web-wasm32 \
  --offline --facts-output /tmp/axiom-w1-facts.json --status
cmake -S . -B /tmp/axiom-w1-web-build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$EMSDK/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
  -DCANVAS_BUILD_RENDER=ON -DCANVAS_BUILD_RF01=ON -DCANVAS_BUILD_SEMANTIC=ON \
  -DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON -DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON \
  -DAXIOM_BUILD_JS_SDK=ON -DAXIOM_BUILD_VERIFICATION=OFF \
  -DAXIOM_CPU_PENDING_ERASE=ON -DAXIOM_ENABLE_NEARHUB_IMPORT=ON \
  -DCANVAS_SKIA_SDK_ROOT="$SKIA_WEB_SDK" -DCANVAS_SKIA_SDK_VARIANT=release \
  -DCMAKE_FIND_ROOT_PATH="$AXIOM_SEMANTIC_RUNTIME_ROOT" -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
  -DCMAKE_PREFIX_PATH="$AXIOM_SEMANTIC_RUNTIME_ROOT" \
  -DProtobuf_DIR="$AXIOM_SEMANTIC_RUNTIME_ROOT/lib/cmake/protobuf" -DAXIOM_PROTOC="$AXIOM_PROTOC"
cmake --build /tmp/axiom-w1-web-build --target axiom_js_runtime -j 6
AXIOM_W1_WEB_SDK=/tmp/axiom-w1-web-build/sdk/web \
  node --test --test-force-exit verification/web-commands/browser.test.mjs
node --test verification/web-commands/contract.test.mjs \
  verification/sdk_js/scene_json_validation_test.mjs verification/sdk_js/api_test.mjs
python3 tools/command-contract/generate.py --check
ctest --test-dir /tmp/axiom-w0-build --output-on-failure
```

The resolver facts supply `AXIOM_SEMANTIC_RUNTIME_ROOT` and `AXIOM_PROTOC`;
`EMSDK` and `SKIA_WEB_SDK` select the same accepted target toolchain and Skia
installation. To repeat the additional real browser regressions, run
`verification/sdk_js/verify_browser.mjs <sdk-dir> <chrome-path> <result-json>
controller` and again with `cpu-worker`, setting `AXIOM_EXPECTED_REVISION` to
the implementation commit. Local raw logs were `/tmp/axiom-w1-browser.log`,
`/tmp/axiom-w1-controller.log`, and `/tmp/axiom-w1-worker.log`.

Not verified: real P1 pairing or credentials, C2/Windows/Android/iOS ABI,
packaged Native SDK at W1, physical touch/IME, genuine network loss, presentation
fences, local durability, Axis or cloud acknowledgement, or release publication.
The PNG and browser input are synthetic. The pre-existing Scene JSON subset and
its latent disabled-stroke differences still apply; see W0 and P0 evidence.
