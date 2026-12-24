# Optional loopback gateway (development candidate)

The host explicitly calls `startLoopbackGateway` with exact browser Origin and
separate, unique, high-entropy browser and MCP client credentials. Each browser
grant names a verified peer and one exact session/canvas pair; each MCP grant
names its permitted session/canvas pairs and operations. The returned port is
bound to `127.0.0.1`. No listener starts on import and the existing stdio and
local Agent entrances are unchanged. The host retains and protects credentials,
provides grants out of band, and calls `revokeBrowser`, `revokeClient`, or
`close` when their authority ends. The browser must stop its Agent on local
revocation, board switch, or teardown.

For the optional browser route, provide the root SDK's
`createWebCommandClient()` to `createLiveAgent` and call `start` with
`{url:'ws://127.0.0.1:<port>/agent',token,gateway:true}` only after the user
grants that specific board. Its controller remains the document owner. The MCP
client connects to `http://127.0.0.1:<port>/mcp` with its own Bearer credential;
discovery is filtered by its grants and each operation requires the exact
session, canvas, and fresh connection IDs. Tokens are sent in an initial
WebSocket frame or HTTP authorization header, never a URL. A loopback HTTP
Bearer credential is not OAuth or a safe Internet-facing deployment; the
gateway does not provide TLS, identity provisioning, or cross-host access.
Do not proxy or expose it to a network.

Each MCP session has its own read-before-write basis, and the existing Live RPC
and SDK perform additional basis checks. Dispatched writes can finish during
revocation or connection loss; an uncertain result is not replayed. Read back
and reconcile before a deliberate new write. Runtime receipts do not assert
presentation, persistence, or cloud acknowledgement.

Reproduce with Node 22 and the package's locked dependencies, then supply an
absolute path to a complete matching Web SDK build and an installed Chrome:

```sh
cd packages/axiom-mcp
npm run build
node --experimental-strip-types --test test/gateway.test.ts
AXIOM_W4_WEB_SDK=/absolute/path/to/sdk/web node --test test/gateway-browser.test.mjs
```

The browser test starts its own loopback servers and an isolated temporary Chrome
profile. The initial test covers discovery, explicit selection, and read against
the real browser and SDK; broader gateway acceptance remains in progress.
