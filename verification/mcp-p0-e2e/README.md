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

## Cross-line acceptance still required

The coordination contract in `/tmp/axiom-p0-43f92/contract.md` is a local
integration candidate, not an SDK ABI. Once A/B/C supply compatible commits,
assemble them only in a disposable isolated checkout and run with the matching
Web JS, WASM and resources. The existing tests above do not qualify RPC v1.
Record all commit IDs and the exact SDK build and browser used. Exercise:

1. Real MCP stdio → server → authenticated loopback WebSocket → browser Agent
   → public Web SDK, including `scene.read`, import, patch and a decoded PNG
   screenshot whose content and generation correspond to the observed scene.
2. Exact origin/token registration; session, canvas and connection isolation;
   stale/superseded connection and foreign target rejection; complete opaque
   basis including lossless integer stamps, stale basis and concurrent writes.
3. Revocation before and during an admitted operation, unauthorized and
   unsupported capabilities, malformed and oversized messages, timeout, and
   disconnect after dispatch. Verify unknown write result `-32006`, no replay,
   reconnect with a new connection ID, fresh read and deliberate retry.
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
