# W15 object and selection verification

The Runtime owns canonical objects, transforms and selection. The SDK hierarchy
read is a bounded owned projection and the existing transform command creates
the Operation. The Live Agent and Gateway hold only authorization, target and
per-client observation state. A subscriber polls on demand; it does not retain
an event journal or backpressure editing. A skipped selection revision yields a
`resync` snapshot rather than a fabricated sequence. Browser disconnect or
grant withdrawal invalidates the old target and subscription. The Headless
owner also rejects an old token across a revoke and new grant on the same
socket. The host must
stop its Agent on local board switch or revocation.

Build matching independent SDKs from the locked Semantic Store and prebuilt
Skia. Do not reuse another worktree's build outputs. Install the MCP package's
declared Node dependencies, or use an isolated prefix with the matching local
SDK facade as described in the Headless README. Then run:

```sh
export AXIOM_W15_NATIVE_SDK="$PWD/out/w15/native-sdk"
export AXIOM_W15_WEB_SDK="$PWD/out/w15/web-build/sdk/web"
export AXIOM_W5_NATIVE_SDK="$AXIOM_W15_NATIVE_SDK"
export AXIOM_W6_NATIVE_SDK="$AXIOM_W15_NATIVE_SDK"
export AXIOM_W6_PROJECT_SAMPLE="$PWD/verification/w6-project/fixtures/axis-web.axiom"
node --test verification/w15-objects/native-hierarchy.test.mjs \
  packages/axiom-mcp/test/w15-native-gateway.test.mjs \
  packages/axiom-mcp/test/w15-subscriptions.test.mjs
node --test --test-force-exit packages/axiom-mcp/test/w15-browser.test.mjs
node --test --test-concurrency=1 verification/w12-sessions/owner-authorization.test.mjs \
  verification/w6-project/native-roundtrip.test.mjs verification/w6-project/managed-owner.test.mjs \
  packages/axiom-mcp/test/headless-multiboard.test.mjs packages/axiom-mcp/test/headless-gateway.test.mjs \
  packages/axiom-mcp/test/headless-project.test.mjs packages/axiom-mcp/test/headless-service.test.mjs
python3 tools/command-contract/generate.py --check
```

The real Native tests cover a nested group, exact IDs and parents, a stale
generation, a targeted transform, unaffected siblings, and the authorized MCP
route. The real Web test drives synthetic pointer input through Chrome and the
matching WASM, then verifies ordered observed deltas, an explicit missed-revision
gap, per-client token isolation, disconnect fencing and a fresh snapshot after
reconnect. The bounded-token and malformed-peer cases also have isolated router
tests. The W12 real native suite covers independently granted same-name boards
and grant epochs. These tests do not establish physical input, Windows DLL,
Android, iOS, power-loss, or network storage behavior. Native CLI selection
observation remains unsupported; the TypeScript Gateway exposes the pull API.
