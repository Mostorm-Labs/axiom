# P1 session routing verification

The test uses the public MCP stdio tools, the repository Agent and two separate
Web SDK Runtimes in an isolated, headless loopback browser. It starts a separate
Agent for each explicitly granted Runtime and adds the same display labels to
their registration in a test-only WebSocket subclass. It imports different
synthetic shapes, verifies each canvas's contents, rejects a foreign basis and
stale connection, reconnects and reselects, and verifies revoking one target
does not revoke the other. It does not contact a real display or persist data.
The target-capability denial case is covered by `live-sessions.test.ts`; P0
contract tests cover unknown in-flight writes and no replay.

```sh
npm run build --prefix packages/axiom-mcp
AXIOM_P1_WEB_SDK=/absolute/path/to/assembled-sdk \
AXIOM_P1_MCP_PACKAGE_DIR="$PWD/packages/axiom-mcp" \
AXIOM_P1_AGENT_PATH="$PWD/packages/axiom-live/index.mjs" \
node --test verification/mcp-p1-sessions/real-two-boards.test.mjs
```

Local development baseline: `origin/main` and worktree HEAD were
`b464755e4386770240291d64f805fb76406ee601` after fetch and fast-forward check.
On Chrome 159.0.8154.113, the two-board test passed with an existing assembled
Web SDK 2.7.0.0, source revision `0ebdbfd48f371bff9222fc18de0d51f1cc426212`,
WASM SHA-256 `40dc7bf63b85308e1e048c00c1509946876438ce07b59f0b13168f38ab0ab078`.
This is a prior SDK build, not a build of the MCP baseline or a release-qualified
matching SDK. MCP npm dependencies came from the local cache with a source-only
SDK module fallback for Node file validation; this is not a package release test.
No Windows/RNW, mobile host, real consent UI, persisted storage, or remote network
verification is claimed.

## Baseline-matched source build

The two-board test also passed on Chrome 159.0.8154.113 against a fresh Web SDK
built from `git archive b464755e4386770240291d64f805fb76406ee601`, using the
locked Semantic SDK resolved offline, the existing prebuilt Web Skia SDK and
Emscripten 6.0.6. The archive SHA-256 was
`9b33ac8df9a201817dae348c8cf7cd1e208fee769d838a1f3d6f0fb165f9a82f`; the
installed WASM SHA-256 was
`3b7f38df0b4bc3ac03685be66492326668250484b3b652bcb5cdce0cb6dbce0e`.
The source archive has no Git metadata, so this SDK correctly reports
`sourceRevision: "unknown"` and `dirty: true`; those build fields do not
independently attest to the archive revision. The matching JS, WASM and resources
were taken from the same install. This is an isolated development build, not a
release-qualified artifact.

On the trusted-adapter candidate, `npm test` passed 20 tests and
`npm run test:contract` passed six. The adapter tests use isolated loopback
WebSockets and a simulated verified-handle policy; they cover cross-device
ownership, per-board grants, revoked liveness, response and dispatch fencing,
reconnect, unknown writes, and the original loopback boundary. A locally
packed MCP tarball also passed an external root-export smoke using cached
dependencies and the source-only SDK fallback. These tests do not authenticate
real devices or establish the correctness of a TLS/pairing implementation.

For trusted wire registration, `npm test` passed 24 tests and the Agent contract
suite passed six. `trusted-registration-tls.test.mjs` also passed against a
disposable `git archive` of the 51 host at `65101abe2`, using its temporary test
CA, client certificates and simulated pairing store. It checks mTLS, explicit
pairing and board grant, the wire confirmation, a routed read and device
revocation over loopback. The test supplies a host wrapper to access the new
adapter; 51 must integrate `beginRegistration` and store the `onRegistered`
target in its own board revocation bookkeeping. This is not a Windows/native
credential, real device, durable store or production network qualification.

```sh
AXIOM_P1_51_HOST=/absolute/path/to/isolated/live-windows \
AXIOM_P1_MCP_PACKAGE_DIR="$PWD/packages/axiom-mcp" \
node --test verification/mcp-p1-sessions/trusted-registration-tls.test.mjs
```
