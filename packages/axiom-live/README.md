# Axiom Live Agent (P0)

An opt-in browser agent for the Axiom Live RPC v1 integration candidate. The
host supplies one public SDK controller, a session ID and a canvas ID. Runtime
continues to own the document, basis validation, edits and receipts. The agent
creates no listener and makes no connection until `start` is called.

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
finish. Reconnect uses a fresh generation and registration and requires a read
before accepting writes. An unknown result or thrown write also requires a new
read; writes are never replayed. Forward complete SDK basis and item results
unchanged. A Runtime commit is not a presentation or durability acknowledgement.

The agent advertises ordinary patch, import and read. It advertises screenshots
only if `exportImage` exists. `atomicPatch:true` is an explicit host assertion
that `controller.applyScenePatchAtomic` exists and guarantees atomicity; leave
it off otherwise. It is disabled in the Demo. The agent serializes calls through
its own queue; user input remains coordinated by the SDK. A hung admitted SDK
call can block later calls until it finishes. Credentials are retained in memory
for reconnect while authorized and discarded when the connection closure is
released after stop.

The staged Web Demo exposes a Live Agent button for each board. Supply the
server's loopback URL and token and click authorize; switch boards or click stop
to revoke. The server's configured allowed Origin must exactly match the Demo
origin. The dialog shows the selected target while connected. P0 has only mock-agent tests; real Server/SDK integration and browser
secure-context/mixed-content behavior require separate verification.
