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
