# MCP P0 integration regression

This independent Node test directory exercises the current MCP public entry
points. It does not implement a second Runtime or change the MCP API. The fake
SDK in `mock-host.mjs` exists only in its child test process. Its screenshot is
an eight-byte PNG signature, not a rendered or decodable image. File tests use
the current file-backed MCP draft, not the Web Runtime or RPC v1.

## Run

Use Node 22.14 or newer and install the package's locked dependencies with the
configured registry or an equivalent local SDK package, then:

```sh
npm run build --prefix packages/axiom-mcp
node --test verification/mcp-p0-e2e/p0.test.mjs
```

To include the optional private 325-object regression, set
`AXIOM_P0_LOCAL_FIXTURE` to an absolute path to the file before the last
command. The test reads that file, works only on a temporary copy, checks the
original bytes are unchanged, and removes the copy. It does not print or commit
the content. Do not place private files in the repository or test artifacts.

If the private `@mostorm/axiom` registry is unavailable, the following was
used locally for **these source-level tests only**. It combines the Web and
shared API sources from the same checkout; it is not a packaged SDK or WASM
qualification. Only use this in a disposable checkout without an existing
`packages/axiom-mcp/node_modules`:

```sh
mkdir -p /tmp/axiom-p0-d-deps
npm install --prefix /tmp/axiom-p0-d-deps --no-save --no-package-lock --offline \
  @modelcontextprotocol/sdk@1.32.3 zod@4.6.7 typescript@5.9.3 @types/node@22.20.8
mkdir -p /tmp/axiom-p0-d-deps/node_modules/@mostorm/axiom
ln -s "$PWD/sdk/web" /tmp/axiom-p0-d-deps/node_modules/@mostorm/axiom/web
ln -s "$PWD/sdk/api" /tmp/axiom-p0-d-deps/node_modules/@mostorm/axiom/api
printf '%s\n' '{"name":"@mostorm/axiom","version":"2.6.0","type":"module","exports":{".":{"types":"./web/axiom.d.mts","import":"./web/axiom.mjs"}}}' > /tmp/axiom-p0-d-deps/node_modules/@mostorm/axiom/package.json
ln -s /tmp/axiom-p0-d-deps/node_modules packages/axiom-mcp/node_modules
npm run build --prefix packages/axiom-mcp
node --test verification/mcp-p0-e2e/p0.test.mjs
rm packages/axiom-mcp/node_modules
```

The offline install requires those exact dependencies in the npm cache. Without
the cache, obtain the locked package dependencies from the configured registry.
The benchmark prints one elapsed wall-clock observation, without a threshold;
it includes MCP transport and validation and is not a Web/WASM performance
claim. A 4096-distinct-object file draft is checked, followed by a 4097-change
rejection and state comparison. Concurrency uses two writes with the same
revision and expects exactly one to commit.

## RPC v1 model and candidate

Install the one isolated, locked test dependency and run the protocol model:

```sh
npm ci --prefix verification/mcp-p0-e2e/rpc
node --test verification/mcp-p0-e2e/rpc/protocol.test.mjs
```

The model is a test-only loopback WebSocket server and simulated Agent. Tests
exercise exact origin and random out-of-band token, target isolation, connection
supersession, revoked access, and a dispatched write interrupted by disconnect
or revocation. They check the unknown outcome and require an explicit new read
on reconnect. A model passing its own tests is not production qualification.
The shared contract update `1adca64573ac093e961ccc3eef4710f880b220e7`
clarifies that revocation cannot prevent a request already sent to the Agent
from entering the SDK before it observes socket closure; local Agent grant
revocation is also required. It also specifies that request IDs are not
idempotency keys, so the sender must not replay writes or reuse outstanding IDs.

To run the same checks on A's isolated built candidate, set
`AXIOM_P0_RPC_ADAPTER` to the absolute path of `rpc/server-adapter.mjs` and
`AXIOM_P0_LIVE_RPC_MODULE` to that candidate's absolute `dist/live-rpc.js`, then
run the same `node --test` command. The adapter translates A's private error
strings to candidate RPC codes; it does not test an actual JSON-RPC error frame.
An adapter for another implementation must export `createHarness({token,origin})`
and return the interface used in `rpc/mock-server.mjs`.

For a separate **real MCP stdio** server plus simulated WebSocket Agent smoke,
set `AXIOM_P0_MCP_PACKAGE_DIR` to the absolute candidate package directory and
run `node --test verification/mcp-p0-e2e/rpc/stdio-candidate.test.mjs`. The
candidate must be built and have its dependencies installed. Neither test is a
real browser or Runtime test. Use a disposable snapshot of the exact commit;
do not import uncommitted files or combine other lines in the D delivery commit.

On A commit `1adca64573ac093e961ccc3eef4710f880b220e7`, the stdio smoke passed.
The server's confirmed policy returns `LIVE_TARGET_UNAVAILABLE` for revoked,
unknown or stale targets to avoid disclosing target state. The model's `-32002`
and adapter mapping test that policy but are not captured numeric wire errors.
The candidate snapshot used offline npm packages and a source-only SDK fallback,
not a release-qualified SDK package.

## Real Web SDK baseline

Provide an assembled SDK directory containing matching JS, WASM and resources,
and the local private fixture as absolute paths:

```sh
AXIOM_P0_WEB_SDK=/absolute/path/to/sdk \
AXIOM_P0_LOCAL_FIXTURE=/absolute/path/to/local-file.axiom.json \
node verification/mcp-p0-e2e/web-baseline.mjs
```

This launches headless Chrome against a short-lived loopback HTTP server. The
fixture is served from memory, never written to an artifact; only counts,
timings, SDK/browser identity, WASM SHA-256 and aggregate difference statistics
are printed. It imports all 325 objects through the public Web SDK, checks every
receipt and exported identity, decodes the SDK PNG in the browser, checks its
dimensions and non-white pixels, and compares exported object values. A
different Chrome path can be supplied with `AXIOM_P0_CHROME`.

The local run used Chrome 159.0.8154.113 and SDK 2.6.0.0, source revision
`60f1b2c311ce744970ffd7c4b4d7f58cfc23a1f5`, WASM SHA-256
`029f4f4c3b902c35dfc94ebee35d41225ef1e1c5eb57c376fbe22a499c44affb`.
All 325 objects applied and the 1212 × 1230 PNG decoded with non-white pixels.
Exact JSON round-trip was false: fill and opacity changes were below 3e-8;
disabled-stroke colors and widths also changed (maximum absolute differences
0.9 and 1). The test records these known differences and rejects other object
differences; it does not establish that changing disabled stroke values is safe
if stroke is later enabled. The separate disabled-stroke test below reproduces
the same behavior on the integrated SDK. Single-run
timings are observations, not performance budgets or interactive latency.

## Real stdio to browser and disabled-stroke reproduction

Set the following to absolute paths: `AXIOM_P0_WEB_SDK` to the assembled Web
SDK, `AXIOM_P0_AGENT_PATH` to B's committed `packages/axiom-live/index.mjs`, and
`AXIOM_P0_MCP_PACKAGE_DIR` to an isolated, built A candidate package with its
dependencies installed. For example, extract the exact B commit with `git show`
into a temporary file rather than using an uncommitted checkout. Then run:

```sh
node --test verification/mcp-p0-e2e/real-web-e2e.test.mjs
node --test verification/mcp-p0-e2e/disabled-stroke.test.mjs
```

Both use ephemeral loopback-only HTTP servers and isolated headless Chrome
profiles, terminate the browser and server on completion, and write no token or
personal scene to disk. The first starts the real A stdio server, loads the
real B Agent into the browser, and passes it a public Web Runtime controller.
It imports a synthetic shape and submits concurrent patches on one basis: one
commits, the other is rejected as `LIVE_BUSY_NOT_DISPATCHED` without reaching
the SDK. A separate direct Runtime edit makes the saved basis stale, allowing
the test to observe the SDK's `STALE` failure and A's conservative
`LIVE_WRITE_OUTCOME_UNKNOWN`, followed by a fresh read. It also decodes and
inspects a PNG returned through MCP. A test-only gate delays calls after B
dispatches them to the controller: one held write times out and retains the
in-flight slot until its late reply, after which a fresh read observes its
commit; a second held write is interrupted by stopping the Agent and returns
unknown, then completes after the gate opens. The fresh connection reads that
one committed change, with a counter checking neither write was replayed.
Revoked and stale-target calls must return
`LIVE_TARGET_UNAVAILABLE` and must not invoke the Runtime. The gate is fault
injection and does not simulate a network failure inside an SDK call.

Local evidence: A implementation `1adca64573ac093e961ccc3eef4710f880b220e7`,
B Agent `1b5452e6a001b5dfb3c306d304c042d11ab13bcd`, C Runtime/SDK
`c5ed4b2cdba35a11836f222d03c15f0db7a54971`, and an isolated clean integration
revision `3d73e5648fe1782618bbd74fbba8350755cc3248` passed in Chrome 159.
The later C verification-only commit `371e6b51effaadf275e8ff2b35c93dba110a234c`
was then cherry-picked into that isolated copy, producing clean integration
revision `3a011b29b4c0fcbb20487c305e2d7bd74d002d9b`; its six changed files are
tests and verification evidence only. The unchanged SDK and Demo built from
`3d73e5648fe1782618bbd74fbba8350755cc3248` were retained for this verification.
Its SDK reports 2.6.0.0 and `dirty=false`; WASM SHA-256 is
`16ee2873d3e1bc9f0b67a6f195498205f79033618ee19b8226e5a72001168f58`
and staged Agent SHA-256 is
`0aa2022856390671ae83e9b9bb8a252dd783076820ebdf46abc86242f12df43c`.
This is a
synthetic localhost HTTP test with programmatic authorization, not the Demo UI,
HTTPS mixed-content, physical input, persistence or presentation verification.
The Demo was assembled from this matching SDK and B Agent, but its UI was not
exercised by these tests.

The second test imports the same synthetic disabled red 8-unit stroke into two
independent real Web Runtimes. Export reads back the default disabled stroke
`[0.1,0.2,0.3,1]` and width 2. Enabling the exported values renders the
default dark stroke (480 dark pixels in the observed PNG); explicitly restoring
the original red and width before enabling renders a thick red stroke (1920 red
pixels). It asserts these outcomes rather than claiming exact JSON round-trip.
For the tested SDK source revision, `createProgrammaticShape` calls
`appearanceProperties` in `runtime/interaction/src/canvas_editing_runtime.cpp`,
which stores `NoStroke` when disabled; `readProgrammaticShape` in
`runtime/composition/src/canvas_runtime_connector_sticky.cpp` leaves the
`CanvasAppearance` defaults for `NoStroke`. The scene adapter also ignores
disabled stroke values in its equality projection at
`sdk/api/internal/scene-json.mjs`. This explains the observed loss in the
pre-existing SDK path. It reproduces on both the older 60f1b2c build and the
clean integrated build above; whether preserving latent disabled paint is part
of the intended public contract is a separate product/Runtime decision.

For the atomic acceptance, set the same three candidate paths and also set the
absolute `AXIOM_P0_LOCAL_FIXTURE`, then run:

```sh
node --test verification/mcp-p0-e2e/atomic-real-e2e.test.mjs
```

The harness advertises atomic support only when the host supplies it and the
SDK reports `scenePatchAtomic=1`. Through real MCP stdio and browser Agent it
adds 325 synthetic shapes in one operation, checks one undo removes all and
one redo restores all, verifies a 4096-shape batch and its single undo, then
checks duplicate IDs and the 4097 limit leave the
scene and generation unchanged. The complete real 325-object fixture has 309
shapes and 16 round-stroke objects: atomic submission must reject the whole
batch without a write or incremental fallback. The 309-shape subset must
succeed atomically and undo in one step. The full mixed fixture is then loaded
explicitly through the old incremental import and its MCP PNG decoded. A
separate Agent grant whose controller reports no atomic capability must reject
the atomic tool without calling either atomic or incremental SDK methods. On
the clean integrated SDK and Agent above this complete test passed; the actual
mixed-scene PNG decoded to 1212 × 1230 with visible pixels. The personal fixture
is held only in memory, and its source bytes are checked unchanged.

## Cross-line acceptance still required

The coordination contract in `/tmp/axiom-p0-43f92/contract.md` is a local
integration candidate, not an SDK ABI. Once A/B/C supply compatible commits,
assemble them only in a disposable isolated checkout and run with the matching
Web JS, WASM and resources. The existing tests above do not qualify RPC v1.
Record all commit IDs and the exact SDK build and browser used. Exercise:

1. Exercise the real Demo consent flow and additional representative scenes
   on the eventual release-qualified SDK.
2. Exact origin/token registration; session, canvas and connection isolation;
   stale/superseded connection and foreign target rejection; complete opaque
   basis including lossless integer stamps, stale basis and concurrent writes.
3. Revocation before and during an admitted operation, unauthorized and
   unsupported capabilities, malformed and oversized messages, timeout, and
   disconnect after dispatch. Verify MCP reports `LIVE_WRITE_OUTCOME_UNKNOWN`,
   no replay, reconnect with a new connection ID, fresh read and deliberate retry.
4. 325-object local file import/edit/export/reopen without writing the personal
   source, 4096 and 4097 boundaries, per-item partial outcomes and atomic patch
   only when advertised. Verify undo through the real Runtime, including the
   effect of each supported batch mode; do not infer undo from file draft edits.
5. Measure repeated read, import, patch and screenshot timings and input
   responsiveness with 325 and 4096 distinct objects. Record methodology,
   distributions and resource use; establish budgets separately.

The mock transport close test establishes only that a pending MCP client call
rejects on local close. It does not establish the RPC unknown-write contract.
The mock screenshot and file draft tests likewise do not demonstrate visual
output, Runtime history, presentation or persistence semantics.
