# W10A entry-point capability and duplication audit

Audit baseline: `d37e788b5e295dbdcee4c014678eef58569a2b7c`, fetched from
`origin/integration/axiom-w10-w24` on 2026-12-25; clean task branch at start.
This is implementation/evidence analysis, not a new public contract or a
claim of release qualification. The current architecture authority is
[manifest](../../docs/notion/manifest.yaml), particularly its listed v0.4
architecture baseline; the [JS](../../docs/planning/sdk/js-v1-contract.md),
[Windows](../../docs/planning/sdk/windows-consumer-v1.md), and
[Shell/Axis](../../docs/planning/sdk/shell-axis-preview-contract.md) contracts
constrain consumer work. W0 is a candidate contract, while the W2–W9 reports
cited below describe specific historical builds. None freezes an additional ABI.

## Entry points and owners

SDK logical version is 2.10.0, local Build 0, ABI/transport 1
([version](../../sdk/version.json)); this does not make all adapters version
2.10. Native MCP reports server `axiom` 0.1.0 and the TypeScript MCP server
reports `@mostorm/axiom-mcp` 0.6.0; Live protocol package is private 0.1.0,
Live Agent 0.2.0, and W0 command candidate 0.1.0. Version strings are distinct:
protocol negotiation, Runtime capability discovery and build identity must all
be checked separately.

| Entry | Default and protocol | Execution / ownership and key difference |
| --- | --- | --- |
| Native CLI | `axiom scene …`; structured JSON/PNG and exit codes; `project` requires explicitly trusted source helper and matching SDK. | Scene JSON value draft uses native CLI core; SDK-backed patch/render imports into isolated Runtime through C ABI. Project routes through W5 owner and Native SDK, supports inspect, shape and transform, save-as or explicit managed store. Scene is not AXMB. [CLI](../../tools/axiom-cli/README.md) |
| Native MCP | `axiom mcp` stdio newline JSON-RPC 2.0, protocols 2024-11-05, 2025-03-26, 2025-06-18; no network unless explicitly configured. | Independent per-process Scene draft; native `render_draft` uses transient SDK Runtime. File grant fixed at startup. Optional Live is separately enabled, not the default. [adapter](../../tools/axiom-cli/mcp/README.md), [draft](../../tools/axiom-cli/draft/README.md), [main](../../tools/axiom-cli/main.cpp) |
| TypeScript MCP | `axiom-mcp --directory … --target …` stdio MCP SDK 1.32.3, Node >=22.14 + Python; `--live-port` separately selects Live mode. | Independent JS Scene draft, root SDK `validateSceneJson`; no `render_draft`. Fixed source/output grant, no-replace. A valid Scene does not prove Runtime importability. [server](../../packages/axiom-mcp/src/server.ts), [package](../../packages/axiom-mcp/package.json) |
| Web commands / Web CLI | root `createWebCommandClient`, W0 vocabulary; W2 playground is local host UI, not an OS shell or remote service. | Host-selected Controller -> existing SDK command and Runtime, not native CLI or MCP. Read basis is consumed on dispatch; import/patch can have committed prefix; atomic only when advertised. Playground boards are in memory, scene/PNG download only. [W2](../../demos/web-cli/README.md), [W1](../../sdk/api/internal/web-commands.mjs) |
| WebMCP | Host opt-in browser `document.modelContext` registration, experimental browser API and secure context. | Selected authorized W1 route; capability-derived tools, no arbitrary file calls. Host owns grants and storage. Status/read/export/patch/screenshot are not AXMB open/save. [adapter](../../demos/webmcp/README.md) |
| Live | Agent explicitly starts connection; Live RPC v1 WebSocket; original mode loopback, Gateway mode wss or loopback ws. | SDK Controller owns document; registration advertises methods, route identity and grants checked; stale/foreign basis rejects. Managed operations exist only with an explicitly capable W5 owner. No listener until started. [Agent](../../packages/axiom-live/README.md), [protocol](../../packages/axiom-live-protocol/contract.md) |
| Gateway | Explicit `startLoopbackGateway` or `startSecureGateway`, MCP Streamable HTTP and Agent WebSocket. | Routes to owner, checks browser and client grants separately; no document owner or independent persistence. Static host credentials, no OAuth issuance/discovery; TLS candidate is not a production identity system. [gateway](../../packages/axiom-mcp/src/gateway.ts), [README](../../packages/axiom-mcp/README.md) |
| Headless | Opt-in source-profile service with trusted newline-delimited administrative stdin; not default MCP nor npm export. | Single-thread Native C SDK owner, W5 exclusive private store, Live and W4 Gateway; checkpoint persists snapshot plus resource bytes. Administrative open/export/save are not MCP tools. Managed saving requires lease, stamp and explicit import. [owner](../../packages/axiom-mcp/headless/README.md) |

Canonical state and commits remain in Runtime/OperationEngine; Scene drafts,
transient previews, project bundle adapters and gateway registries are not
canonical document owners. Axis/external host owns storage outside explicitly
managed W5 store. Runtime receipt, presentation, local durable checkpoint and
cloud acknowledgement are four distinct facts.

## Same project: observed and supported boundaries

Fixture: [axis-web.axiom](../w6-project/fixtures/axis-web.axiom), SHA-256
`65e2261dd6565641eaca58964f98724641e6dc97697469e5e1b93ef9fab44a6b`,
a synthetic sticky + image with missing CJK and Excalifont bytes supplied via
authorized resolver as documented in [W6](../w6-project/README.md). Each test
must use isolated copies and identify actual build and resources. Definitions:
**measured** means this audit run; **historical** means linked past report;
**missing** means the entry itself has no such operation; **blocked** means an
unresolved verification or environment limitation; **N/A** means routing alone
is not an owner. Do not convert historical or mocked evidence into current Runtime proof.

| Entry | Open / read | Modify | Preview | Save / reopen | Resources, authorization, errors |
| --- | --- | --- | --- | --- | --- |
| Native CLI Scene | **Measured rejection** for same AXMB bytes (`scene validate` exit 2). | **Missing** for AXMB in Scene mode. | **N/A** after rejection. | **N/A**; no output created. | Format rejected, not a lossy subset. `project` source helper is separate. |
| Native MCP default draft | **Measured rejection** `INVALID_JSON` for AXMB renamed to authorized `.axiom.json`. | **Missing** for that format in default draft. | **N/A** after rejection; native `render_draft` exists for supported Scene. | **N/A**, no output; input hash unchanged. | Fixed startup grant and revision; no arbitrary path. A matching 2.10 Runtime Scene cycle passed locally, see run notes. |
| TypeScript MCP default draft | **Measured rejection** of the identical renamed AXMB. | **Missing** for AXMB in default draft. | **Missing** `render_draft`. | **N/A**, no output; input hash unchanged. | The error text contains a Python UnicodeDecodeError traceback including local helper path, unlike Native `INVALID_JSON`; do not treat error text as equivalent. Both returned tool error. |
| Native CLI `project` | **Measured** W6 real AXMB read, 2 objects and 3 resources. | **Measured** create shape; bounded subset. Transform also exercised by the Live project path. | CLI project has **no direct preview command**; can use another authorized owner/Live route. | **Measured** save-as and managed copy reopened; stale stamp rejected. | Requires explicit helper, library and font grants, no source overwrite; W9 records managed example. |
| Web command / WebMCP | **Measured:** W1 Scene read of this image/sticky document rejects unsupported content; W6 host opens AXMB via separate project adapter. | W1 Scene edits cannot represent full fixture; other Controller/project operations are separate. | **Measured** W1 PNG and flagged WebMCP screenshot. | W1/WebMCP **missing** project file open/save; W6 Demo host save-as is separate. | **Measured:** W8 on real Web/WASM rejects Scene read for this fixture; a separate host capture/reopen retains its three resource IDs and hashes. [W8](../w8-drawing-sandbox/README.md) |
| Web CLI Playground (W2) | **Measured:** after the verification-server fix, five independent cold starts reached Ready. | **Measured:** Scene patch, import and atomic operations with grants. | **Measured:** PNG preview. | **Missing** project open/save; Scene/PNG downloads verified. | Two pre-fix default-server failures and the controlled queue experiment are retained below; the server fix does not change Runtime or storage. |
| Live / Gateway | **N/A** direct filesystem open; authorized target owner supplies project basis. | Project create/transform when advertised; authorization and fresh full basis per call. | Screenshot when advertised. | Only managed owner advertises managed save; external project returns `saveAsRequired`. | Gateway forwards under independent client/browser grants; no resource bytes or lease in public project basis. **Measured** through Native MCP/Live and TypeScript Gateway/Headless; details below. |
| Headless | Host admin opens AXMB and binds authorized resources. | Authorized project operations through Native Runtime. | PNG via authorized Controller/Live screenshot. | W5 private managed store or explicit save-as; restart/reopen possible. | Resource missing/mismatch rejects; write interruption fences owner. **Measured** with the matching Native SDK, including restore after restart; details below. |

[format_boundary.py](format_boundary.py) uses two private temporary directories,
identical fixture bytes, MCP initialization and `tools/list`, and confirms
rejection, source hashes and no output. It intentionally changes the filename
to exercise the Scene-only grants; it does not claim AXMB support. Existing
[W6 real-project tests](../w6-project/README.md) and
[Headless project test](../../packages/axiom-mcp/test/headless-project.test.mjs)
cover the capable routes and are the minimal positive checks. A skipped test
is not a pass. See run evidence below for actual build provenance and limits.

## Reuse and overlap

The historical CLI design proposal at `b464755e4386770240291d64f805fb76406ee601`
(SHA-256 `fa99ac33a2188bc76d74d4fc64e91c3081e2c5a55c6e682253bba9b7a0054341`;
local review artifact, not current authority) called B a C++/C ABI CLI and
identified missing headless support then. It predates W5/W6. Reuse the delivered
SDK-backed CLI, native headless and existing Scene core; do not implement a
second Runtime, Scene mutation engine, or document owner. That old assessment
of absent headless support is historical, not today's capability verdict.

| Work | Existing evidence / disposition |
| --- | --- |
| C0 | stdio framing, lifecycle, size bounds, owner-thread and failure semantics: retain and test ([C0](../native-mcp-c0/README.md)). |
| C1 | file grants, Scene drafts, exclusive save-as and transient preview: retain compatibility; TS has parallel draft/file implementations and no preview, so schemas/errors must be compared before consolidation ([draft](../../tools/axiom-cli/draft/README.md), [TS](../../packages/axiom-mcp/src/server.ts)). |
| C2 | opt-in native Live registry, route, loopback/trust and shared owner supervision: reuse; per-connection policy and protocol limits are not replaceable by file drafts ([Live](../../tools/axiom-cli/live/README.md), [C2 evidence](../native-mcp-c2)). |
| C3 | explicit selection and qualification; retain current opt-in defaults and package checks ([C3](../native-mcp-c3), [commit](https://github.com/Mostorm-Labs/axiom/commit/1ec6433c3)). |
| W0–W1 | generated inventory/vectors and root Web client: reuse but W0 generated declarations are not wired everywhere or a public ABI; reconcile schema/result discrepancies ([W0](../../tools/command-contract/README.md)). |
| W2–W3 | independent host UIs on W1; retain host lifecycle/grant semantics, do not duplicate Runtime; browser support remains experimental ([W2](../web-cli/RESULTS.md), [W3](../webmcp/README.md)). |
| W4–W6 | Gateway routing, W5 owner and W6 AXMB adapter/managed handoff: reuse distinct responsibilities and shared lease/stamp; fill gaps in bounded editing, resources, product compatibility and platform support ([W5](../w5-headless/RESULTS.md), [W6](../w6-project/README.md)). |
| W7–W9 | source-profile layout, bounded host interpreter and editable templates: reuse as consumers, not public engine owners; W7 W5 section limitation, W8 host trust and W9 flat-layout limits remain ([W7](../w7-frame/README.md), [W8](../w8-drawing-sandbox/README.md), [W9](../w9-agent-skills/README.md)). |

Potential retirement is limited to duplicate adapters **after** demonstrated
parity, migrated consumers and rollback coverage. Neither native nor TS draft,
nor the existing default MCP entry, can be removed on this audit alone.
C++ and TS both implement Scene draft validation/patch and file publication;
W0 projections do not themselves make those paths identical. WebMCP, Live and
Gateway duplicate routing/grant checks intentionally at different trust
boundaries; removal without equivalent fencing is unsafe.

For W11–W14, use these as gates, not an assertion of each work item's scope:
freeze entry-specific protocol/version/error compatibility and capability
discovery, run the same fixture and invalid/foreign/stale/grant tests against
matching builds, demonstrate owner-thread and receipt behavior, and retain old
paths until explicit opt-in migration is proven. Before rollback, fence all
writers, drain or establish termination of admitted calls, retain the current
checkpoint and resources, verify the old reader supports the resulting format,
and obtain a fresh route/basis/lease. A timeout, disconnect, revocation, process
exit or publication error after dispatch is **unknown**, not a failed write:
never blindly replay. Inspect the output and owner state, reconcile effects and
partial results, then deliberately issue a new write. A fresh read alone does
not prove an earlier in-flight write has stopped. Preserve a W5 recovery marker
and require explicit operator reconciliation; never clear it to enable rollback.

## Local run and reproduction

On macOS 27.2.1 arm64, Node 22.14.0, Chrome 159.0.8154.113,
Native SDK 2.10.0.0 was built from the clean audit base using the locked
Semantic v2 Store and prebuilt Skia; a second Semantic resolution was offline.
The Native install's manifest records `dirty:false`, target `macos-arm64`,
`NOT_QUALIFIED`. Framework SHA-256:
`e4b0fd62333bf8d35478b088794e703bcd576088961daf0b1a8eb7ec7d37da35`;
the CLI built from this tree against that install has SHA-256
`3b098d9921c57b827674e467fa00d215909fd7893e39a3419f2e25f12208cfaa`.
This development build was ad hoc signed, not published or notarized.

- The two MCP draft format probe used that CLI and TypeScript 0.6.0 source
  built against a temporary source-copy JS facade, not an installed SDK/WASM
  release. Both negotiated 2025-06-18, produced a tool error, preserved the
  input hash and created no output. Native advertises `render_draft`; TS does
  not. The TS helper emitted a `UnicodeDecodeError` traceback with its local
  path; native returned `INVALID_JSON`. The native CLI returned exit 2 for
  `scene validate` of the AXMB bytes. This is a format boundary, not a
  resource validation test.
- `file_cycles.py` with the matching native executable and the checked-in Scene
  fixture passed one sandboxed open/patch/PNG/save/readback cycle, stale and
  overwrite checks, and independent CLI validation. It denies network and
  child execution, and measures a different Scene JSON fixture, not the AXMB.
- Native project/Headless tests passed 11/11 with no skips. The same AXMB fixture
  opened with authorized resources, changed from two to three objects, compared
  shape and three resource identities/hashes and PNG on reopen; a separate real
  MCP Gateway test checked image and font resources, screenshot, read-only and
  foreign-client denial, stale basis and managed stamp, save, service restart,
  and restored shape/image transform. Interrupted saves before and after
  publication fenced the owner without replay, and an out-of-band change was
  not overwritten. Native CLI and MCP project tests passed 3/3 with no skips,
  including external save-as, managed import/save, source immutability and
  fresh Runtime readback. These exercise cooperating local writers on macOS;
  they do not prove power-loss behavior, hostile same-account isolation, cloud
  persistence or other platforms.
- Matching Web SDK: `readBuildInfo()` reported 2.10.0.0, source
  `d37e788b5e295dbdcee4c014678eef58569a2b7c`, `dirty:false`; JS SHA-256
  `277bc719e1685cf0263d6b9ce103e731b195e9aea889b8d99f84619a50625648`,
  WASM SHA-256 `dd293236bc0c52111f4e1eb63ad25d5b6d15565eec1fe06a37073f09767b7117`.
  Four isolated Chrome tests passed without skips: W1 commands, real flagged
  WebMCP, W8 sandbox and Web/Native AXMB round trip. The fixture opened in Web,
  grew from two objects to three, preserved resource IDs and hashes and was
  restored in a new Native host. Native then transformed and saved the managed
  copy and Web reopened it. Browser/Native PNGs had the same 373x273 dimensions;
  63 of 407316 channels differed, by at most one level, within the test's 0.1%
  tolerance. This is not a universal pixel golden. W8 checked the fixture's
  Scene read rejects unsupported objects while a host-owned copy preserves all
  three resources. Real W1/WebMCP partial writes and a deliberately discarded
  response required fresh reads; this is fault injection, not a network outage.
- **W2 failure and verification-server fix:** before the fix, the unchanged
  default-server browser test failed twice after 60 seconds at `Starting SDK…`.
  One CDP diagnostic captured `net::ERR_CONNECTION_RESET` for the SDK
  `internal/anchor-layer.mjs`, `api/internal/scene-json.mjs` and
  `api/internal/web-commands.mjs` requests; another cold diagnostic reached
  Ready. Python 3.12.14's default `ThreadingHTTPServer.request_queue_size` was
  5; tracing the actual server socket confirmed `listen(5)` and that the prior
  independent wrapper actually called `listen(128)`. Under a controlled test
  that briefly stopped acceptance and sent 40 concurrent HTTP requests for
  four actual SDK modules, two default-queue runs returned 5 successful
  responses each with 35 and 30 connection resets respectively (the latter
  also had three `OSError` and two broken pipes); with 128, two runs returned
  40/40 correct bytes. This demonstrates that a small accept queue can cause
  the observed class of failures under a burst; it does not prove it was the
  sole cause of every original failure. No Runtime or product code was changed.

  The W2 verification server now requests an accept queue of at least 128,
  respecting larger interpreter defaults. The new regression uses the actual
  server, traces its `listen` call, briefly stops acceptance, dispatches 40
  connections for real SDK modules, compares every returned content hash, and
  verifies clean process, staging directory and socket teardown. It passed
  three cold rounds with the matching Web SDK at 40/40 each and three with a
  synthetic SDK. Five separate Chrome cold starts then passed every original
  W2 interaction assertion with 19 SDK requests and zero page-target SDK
  network failures each. The queue is bounded and the test does not establish
  behavior under unlimited load or prove that other reset causes cannot occur.
  The unflagged WebMCP test separately passed its unsupported fallback; flagged
  real WebMCP passed as described above.

- Source-level tests passed 18/18 for W0/Web CLI/WebMCP and W7/W8 pure tests,
  26/26 for Live mock-agent and project bundle/file tests, and 29/29 for TS MCP
  tests with the temporary source-copy facade and locked direct npm dependency
  versions. These include simulated Controllers; no WASM or real browser is
  implied. An initial combined invocation without required W9 SDK variables
  had 6 passes, 1 skip and 2 failures due to missing prerequisites; it is not
  counted as a passing W9 test run.

The source-only TypeScript setup in this run copied `sdk/api` and `sdk/web`
into a private npm prefix and pointed its root export to `web/axiom.mjs`; npm
installed the exact direct versions in `packages/axiom-mcp/package.json` from
the public registry. This avoids the unavailable private SDK registry, but is
not an installed-package or WASM qualification and transitive resolutions are
not claimed as locked. A matching packaged SDK and the existing package tests
are required for those claims. To reproduce this limited source probe after the
Native build, in a disposable checkout with no pre-existing `node_modules`:

```sh
mkdir -p out/w10a/npm
npm install --prefix "$PWD/out/w10a/npm" --ignore-scripts --no-audit --no-fund \
  @modelcontextprotocol/sdk@1.32.3 zod@4.6.7 ws@8.23.4 \
  @types/node@22.20.8 @types/ws@8.18.1 typescript@5.9.3
mkdir -p out/w10a/npm/node_modules/@mostorm/axiom
cp -R sdk/api sdk/web out/w10a/npm/node_modules/@mostorm/axiom/
node -e 'const fs=require("fs"); fs.writeFileSync("out/w10a/npm/node_modules/@mostorm/axiom/package.json",JSON.stringify({name:"@mostorm/axiom",version:"2.10.0",type:"module",exports:{".":{types:"./web/axiom.d.mts",import:"./web/axiom.mjs"}}}))'
ln -s "$PWD/out/w10a/npm/node_modules" packages/axiom-mcp/node_modules
npm --prefix packages/axiom-mcp test
```

The created symlink is an untracked task artifact; remove it after the tests.
`dist`, `out` and `.deps` are ignored build artifacts and must be accounted for
before cleanup. Never replace a pre-existing dependency directory.

Reproduce using a clean worktree at the audit base (or record a different
revision), an isolated `out/w10a` and matching built Native SDK/CLI. The source
MCP tests need their documented npm dependencies; install them into a private
test prefix, do not change the published SDK package or its lock. A complete
matching Web build is needed for browser tests. Explicitly inspect skips.

```sh
python3 tools/setup_build_environment.py --core --semantic --status
python3 tools/setup_build_environment.py --semantic --offline --status
python3 tools/release/build_native_sdk.py --target macos-arm64 \
  --build out/w10a/native-build --output out/w10a/native-sdk --offline --macos-adhoc-sign
cmake -S tools/axiom-cli -B out/w10a/cli-build \
  -DAXIOM_JSON_INCLUDE_DIR="$PWD/.deps/nlohmann-json/single_include" \
  -DAXIOM_NATIVE_SDK="$PWD/out/w10a/native-sdk" -DBUILD_TESTING=OFF
cmake --build out/w10a/cli-build --parallel 4
cmake --install out/w10a/cli-build --prefix "$PWD/out/w10a/native-sdk"
# Build packages/axiom-mcp/dist with its locked dependencies and matching SDK.
python3 verification/w10a-capabilities/format_boundary.py \
  --binary out/w10a/native-sdk/bin/axiom --server packages/axiom-mcp/dist/server.js \
  --fixture verification/w6-project/fixtures/axis-web.axiom
python3 verification/native-mcp-c0/file_cycles.py --binary out/w10a/native-sdk/bin/axiom \
  --fixture tools/axiom-cli/examples/scene.json --iterations 1
export AXIOM_W6_NATIVE_SDK="$PWD/out/w10a/native-sdk"
export AXIOM_W6_PROJECT_SAMPLE="$PWD/verification/w6-project/fixtures/axis-web.axiom"
export AXIOM_W6_CLI="$AXIOM_W6_NATIVE_SDK/bin/axiom"
node --test verification/w6-project/native-roundtrip.test.mjs \
  verification/w6-project/managed-owner.test.mjs packages/axiom-mcp/test/headless-project.test.mjs
node --test verification/w6-project/managed-cli.test.mjs packages/axiom-mcp/test/cli-project.test.mjs
node --test verification/webmcp/adapter.test.mjs verification/web-commands/contract.test.mjs \
  verification/web-cli/cli.test.mjs verification/w7-frame/layout.test.mjs verification/w8-drawing-sandbox/sandbox.test.mjs
node --test packages/axiom-live/test/*.test.mjs verification/w6-project/project-bundle.test.mjs \
  verification/w6-project/project-files.test.mjs
python3 tools/command-contract/generate.py --check
# Default W2 server and original browser interaction assertions:
AXIOM_W1_WEB_SDK="$PWD/out/w10a/web-build/sdk/web" \
  python3 verification/web-cli/server_concurrency_test.py
AXIOM_W1_WEB_SDK="$PWD/out/w10a/web-build/sdk/web" \
  node --test --test-force-exit verification/web-cli/browser.test.mjs
# Omit AXIOM_W1_WEB_SDK for the synthetic server concurrency case.
# After the complete matching Web SDK is built using W5 instructions:
export AXIOM_W1_WEB_SDK="$PWD/out/w10a/web-build/sdk/web"
export AXIOM_W3_WEB_SDK="$AXIOM_W1_WEB_SDK"
export AXIOM_W6_WEB_SDK="$AXIOM_W1_WEB_SDK"
export AXIOM_W8_WEB_SDK="$AXIOM_W1_WEB_SDK"
node --test --test-concurrency=1 --test-force-exit \
  verification/web-commands/browser.test.mjs verification/webmcp/browser.test.mjs \
  verification/w6-project/browser-roundtrip.test.mjs verification/w8-drawing-sandbox/browser.test.mjs
```
