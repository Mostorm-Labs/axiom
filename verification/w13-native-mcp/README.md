# W13 isolated MCP comparison

This driver uses the official `@modelcontextprotocol/sdk` Client and
StdioClientTransport against the real Native `axiom mcp` and TypeScript
`dist/server.js` processes. It uses separate copies of the same synthetic Scene
fixture, 100 sequential patch/read pairs per server, full-content and revision
checks, stale/invalid/duplicate-save checks, and independent output files.
It reports nearest-rank p50/p95/p99 end-to-end client latencies, counts, tool
sets, errors and executable/fixture hashes. These are resident draft timings,
not cold start, Runtime document editing, production UI, durability, or an SLA.

The fault drill wraps Native stdio in `drop-response.mjs`, forwards exactly one
save and discards the actual response. The client times out, confirms the relay
saw and dropped that response, reads the live draft and the resulting file,
stops Native, then explicitly opens that file in TypeScript. It sends no second
save. This is deterministic injected response loss, not a crash, power loss, or
automatic failover. Unknown real outcomes require checking that the old writer
has stopped and inspecting the target before deciding on a new write; never
replay an unknown write or reuse its revision blindly.

## Candidate and setup

Build the Native SDK and CLI and TypeScript server from the **same full source
revision**. Verify the Native `native-manifest.json` revision, target, dirty
state, version, and each listed file hash; record separately the CLI and TS
server hashes printed by the driver. Build the CLI with the locked JSON include
and that SDK, as in `tools/axiom-cli/README.md`; on Windows install the matching
DLL and `icudtl.dat` alongside `axiom.exe`. The native SDK is an unqualified
local development build. Use a matching Web SDK for TypeScript's
`@mostorm/axiom`, the MCP package's lockfile and a Node >=22.14 installation.
The TypeScript file helper needs `python3` on POSIX. Windows x64 needs
trusted 64-bit CPython 3.12+ as `python.exe` on an absolute PATH entry.
Keep build and temporary outputs local and isolated.

For this Scene draft test, `prepare-typescript.py` stages the same-source Web
facade and API with the same path rewrites used by `sdk/web/CMakeLists.txt`,
installs the other dependencies from the MCP lock, and compiles the TS server.
It uses a local source-profile SDK without WASM; it is not a Web SDK package or
browser qualification. An actual matching built Web SDK is also suitable.

Example arguments (use absolute paths; PowerShell users use `$env:...` and native
path separators):

```sh
python3 verification/w13-native-mcp/prepare-typescript.py --output out/w13/ts --offline
# Set MCP_SDK_ROOT and TS_SERVER to the two absolute paths printed above.
mkdir -p out/w13/tmp
node verification/w13-native-mcp/compare.mjs \
  "$MCP_SDK_ROOT" "$NATIVE_BIN" "$TS_SERVER" \
  "$PWD/tools/axiom-cli/examples/scene.json" "$PWD/out/w13/tmp" 100
python3 verification/w11-contracts/compare.py "$NATIVE_BIN" "$TS_SERVER"
python3 verification/w11-contracts/file_outcome_test.py
```

To reproduce the Native-only portion when the TS file path is unavailable:

```sh
node verification/w13-native-mcp/native-probe.mjs \
  "$MCP_SDK_ROOT" "$NATIVE_BIN" \
  "$PWD/tools/axiom-cli/examples/scene.json" "$PWD/out/w13/tmp" 100
python3 verification/command-contract/test_contract.py "$NATIVE_BIN"
python3 verification/command-contract/test_live_discovery.py
node verification/command-contract/live_stdio_probe.mjs "$MCP_SDK_ROOT" "$TS_SERVER"
```

The independent Native probe checks 100 full scene/revision reads and patches,
error results, source preservation, and one injected dropped save response with
readback before closure. It cannot establish TS interoperability or fallback.
The Live stdio probe only checks discovery, descriptions and rejection of an
absent target; the separate W16 Native Gateway test exercises actual calls.
On Windows use the equivalent absolute paths and output directory in PowerShell.
To rerun the cross-entry comparison use `compare.mjs` above and report its
failure honestly if the TS file helper remains unavailable.

`MCP_SDK_ROOT` is the directory `node_modules/@modelcontextprotocol/sdk`,
`NATIVE_BIN` is the installed `axiom`/`axiom.exe`, and `TS_SERVER` is its
matching `dist/server.js`. Save the JSON output and both source and artifact
identities for the report. Do not transplant opaque revisions between servers.
The test creates and removes a unique directory under the given parent; it never
uses real user files. Preserve a failed run's console output and investigate
before making any platform claim.

## Coverage and Linux boundary

The accepted full Skia lock `r1-full-skia-sdk.lock.json` has no Linux target,
while `tools/release/build_native_sdk.py` does not accept Linux. The Semantic
SDK has a Linux x86_64 target, and `sdk/native/CMakeLists.txt` defines a generic
shared target, but neither establishes a supported, reproducible full Linux
Native SDK. An SDK-less `tools/axiom-cli` build does not compile MCP stdio;
it cannot qualify the requested read/write path. Linux needs an accepted locked
Skia SDK and Native build/install/loader verification plus real x64 execution;
producing a new Skia SDK is outside this task's dependency authority. No
emulation or other platform substitutes for real Linux or Windows evidence.

Tool descriptions and full error vectors are additionally checked by W11.
The driver covers local Scene draft file operations only, not Live gateway,
W12 headless authorization, rendering comparison, real production clients,
other documents, remote transport, release packaging, or Windows/Linux until
actually run there. Native exposes `render_draft`; TypeScript does not. Default
entry selection and publication are outside W13.

## Full installed-package cross-check

With a clean checkout of the tested product revision, build the full Web SDK
with `verification/w5-headless/build_web.py` using offline Semantic facts,
locked Emscripten 6.0.6 and verified locked Web Skia. Install its SDK component
with `cmake --install <web-build>/sdk/web --prefix <web-install>`. Validate
`<web-install>/js` with `tools.release.web_package.validate_js_features`, and
create a local `js-sdk` ZIP using `tools.release.preview_package.package_tree`
with the exact clean revision and SDK version. Verify/extract it with
`tools.ci.test_mcp_sdk.extract_verified` before `npm pack` of the extracted
SDK. Pack the matching MCP source with compiled `dist` and its original
`package.json` (`npm pack <package-directory> --ignore-scripts`); install both
local tarballs together in a fresh external npm consumer. Use the exact lock
for all remaining MCP dependencies. These are local candidate packages only.

From that consumer run a copy of `packages/axiom-mcp/test/installed.mjs` with
its `test/assets/login.axiom.json` copied beside it. Run the W13 driver with
`MCP_SDK_ROOT` and `TS_SERVER` pointing inside that consumer and Native built
from the same product source. To verify the Native Runtime render separately,
run `verification/native-mcp-c0/sdk-file-client.mjs` with the installed MCP SDK
root, the synthetic Scene fixture and the installed Native CLI; its macOS test
uses `sandbox-exec`. To check the actual installed Web Runtime separately,
run `AXIOM_W1_WEB_SDK=<consumer>/node_modules/@mostorm/axiom node --test
--test-force-exit verification/web-commands/browser.test.mjs` with Chrome.
The latter is a direct Web command test, not an MCP Live test. See RESULTS for
which paths actually executed a Runtime and the package identities.
