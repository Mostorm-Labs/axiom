# Axiom Live Agent (P0)

An opt-in browser agent for the Axiom Live RPC v1 integration candidate. The
host supplies one public SDK controller, a session ID and a canvas ID. Runtime
continues to own the document, basis validation, edits and receipts. The agent
creates no listener and makes no connection until `start` is called.

The optional MCP gateway mode also uses the existing root SDK command client:
pass `commands:createWebCommandClient()` and a synchronous host `authorize`
callback, then explicitly call `start({url,token,gateway:true})`. Gateway mode
accepts `wss:` or loopback `ws:`; the original mode remains loopback only.
The secret is sent in an initial WebSocket frame, and each reconnect registers a
new route and needs a fresh read. Set `sessionName` and `canvasName` only as
untrusted display labels. The host still must stop the Agent when the selected
board or grant changes. The gateway's authentication and scope are documented
in the MCP package; the browser Agent itself is not an identity provider.

When the supplied Controller supports the existing basis, index, resource
catalog, shape and transform calls, the Agent additionally advertises
`document.basis`, `document.createShape`, and (when available)
`document.transform`. They operate on the full Runtime even when Scene JSON
cannot represent it. The summary contains IDs and content hashes, not bytes or
resource tokens. Every write consumes a fresh project basis and is checked
again by the Runtime; a project basis does not authorize Scene writes or vice
versa. In Gateway mode the Agent checks the same host authorization callback
before and after each project call; the Gateway separately checks its
per-client grant and basis. See the [Live protocol contract](../axiom-live-protocol/contract.md)
for grants, revocation and unknown-outcome handling.

When the SDK cannot enumerate a hierarchy, the basis result explicitly has
`index:null` and `indexStatus:"unsupported"`; when supported, `visibleIndex`
separately reports visible scene IDs and kinds, not a complete canonical index.
Visible or independently known object IDs can be used with that fresh basis.

An exclusive W5 managed owner can additionally expose managed info and save;
the active lease stays inside the owner. Ordinary browser controllers do not
advertise this capability. External files need save-as or explicit import into
the owner's private store.

When the matching SDK advertises `features.objectHierarchy`, `document.query`
reads canonical IDs, parent IDs, kinds, parent-local transforms and direct
selection flags with exact optional filters. The result has a complete basis,
but a separate `document.basis` read is required for a project write. The
`document.selection` capability reads the existing selection owner; it does
not attach an Operation custody subscriber. Both calls recheck Gateway grants
after the SDK read. Hosts must stop the Agent on revocation or board switch.

```js
import {createLiveAgent} from '@mostorm/axiom-live';
const agent = createLiveAgent({controller, sessionId, canvasId,
  onState: state => console.log(state)});
// Only after the user explicitly grants this target:
agent.start({url: 'ws://127.0.0.1:8765', token});
// On revoke, board switch, or host teardown:
agent.stop();
```

Provide a token out of band; do not put it in the URL, persist it or log it.
The listener must enforce its own loopback binding, exact Origin, token and
resource limits. The grant includes both reading and writing. Stop closes the
connection and denies queued work, but an SDK operation already admitted can
finish. A remote-only revocation cannot fence work until this browser observes
the socket closing; apply the local stop at user revocation or board switch.
Reconnect uses a fresh generation and registration and requires a read before
each dispatched write, including after `noChange`, rejection or an unknown
result; writes are never replayed. Forward complete SDK basis and item results
unchanged. A Runtime commit is not a presentation or durability acknowledgement.
Any structured `STALE` failure also requires a read, even when earlier items
committed. Each connection retains up to 4096 request IDs; a duplicate or a
further ID at that limit closes it rather than replaying or forgetting a write.
IDs are limited to 128 characters. A reconnect starts a new ID namespace and
still requires a fresh read.

The agent advertises ordinary patch, import and read. It advertises screenshots
only if `exportImage` exists. After explicit authorization, the agent reads the
mounted SDK build info and advertises atomic patch only when
`features.scenePatchAtomic` equals 1 and `applyScenePatchAtomic` exists.
Missing or failed capability discovery leaves atomic unavailable, including on
older SDKs; `atomicPatch:false` opts out. It never falls back to ordinary patch.
The agent serializes calls through
its own queue; user input remains coordinated by the SDK. A hung admitted SDK
call can block later calls until it finishes. Credentials are retained in memory
for reconnect while authorized and discarded when the connection closure is
released after stop.

The staged Web Demo exposes a Live Agent button for each board. Supply the
server's loopback URL and token and click authorize; switch boards or click stop
to revoke. The server's configured allowed Origin must exactly match the Demo
origin. The dialog shows the selected target while connected.

`npm test` runs the mock Agent and board tests. `test/browser-real.mjs` is an
opt-in isolated Chrome test of a separately staged Demo and matching SDK/WASM.
It uses a temporary loopback WebSocket peer, exercises keyboard consent and
revocation, actual edits and stale/conflict readback, decoded PNG, board switch,
and a separate public Controller. Install `playwright-core` and `ws` in a
temporary directory and pass its `node_modules` as `AXIOM_LIVE_TEST_MODULES`.
Set `AXIOM_WEB_DEMO_DIR`, `AXIOM_LAN_ADDRESS`, `AXIOM_DEMO_TLS_CERT`,
`AXIOM_DEMO_TLS_KEY`, and `CHROME_EXECUTABLE` to the assembled Demo, LAN host,
test certificate and its private key outside the served directory, and browser.
The certificate must cover the LAN host. The test starts its own HTTPS server
and a fresh headless browser profile; if the certificate is untrusted it uses
the browser's site-specific warning confirmation, not disabled security checks.
Run `node packages/axiom-live/test/browser-real.mjs`. It stops its own services
when complete. Set `AXIOM_EXPECT_ATOMIC=1` with an atomic-capable SDK to also
verify atomic insert, noChange, rejection and reread. A real MCP Server and
production deployment are separate tests.
