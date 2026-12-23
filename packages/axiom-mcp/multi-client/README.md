# Shared local Live owner

This opt-in, separate package depends on the `@mostorm/axiom-mcp` 0.3.0 route containing `registerLiveRpcTools`; the ordinary file and Live stdio modes are unchanged. One supervised owner holds one `LiveRpcServer`, and every authenticated stdio client gets its own routing policy. The existing route owns target identity, capabilities, basis, in-flight fencing, and write receipts.

The implementation requires Node 22.14+, Python 3 with `fcntl.flock`, and a canonical absolute directory owned by the current user and inaccessible to other users, normally mode `0700`. On macOS resolve `/tmp` or `/var` symlinks before starting. This candidate supports POSIX Unix sockets only; it does not support Windows named pipes or ACLs. The socket is mode `0600`; a kernel lock serializes owners and permits a replacement to remove the old socket. Keep the directory and lock private and unchanged while in use. This protects against other OS users, not hostile processes running under the same account, which may inspect process memory or environment.

Install this package together with the matching, built 0.3.0 MCP route. Supply `AXIOM_LIVE_TOKEN` and `AXIOM_SHARED_GRANTS` to the trusted supervisor through its environment. The latter is a JSON array of grants: each has a unique secret `token` of at least 32 bytes and a `targets` array of `{sessionId,canvasId,permissions}`. Permissions are explicitly `read`, `write`, and `revoke`; everything else is denied. The grant identifies a board; every operation still needs the complete current `{sessionId,canvasId,connectionId}`. Each client receives only its own secret through `AXIOM_IPC_TOKEN`. Generate secrets securely and do not place them in arguments, logs, or the shared directory.

Start the trusted supervisor as a foreground child with its stdin kept open:

```sh
axiom-mcp-shared-owner /canonical/private/directory 4187 http://localhost:5173
```

Its stdout emits newline-delimited JSON status, including `{"type":"ready","pid":...,"port":...,"restarted":...}`. The exact origin and loopback-only Agent token retain their existing checks. Port `0` chooses a new port on each owner start, which the Agent host must obtain from the next `ready` event. An explicitly authorized Agent must reconnect and obtain a new connection ID after owner loss; this package does not grant or automatically reconnect Agents.

Run each MCP client's stdio command as `axiom-mcp-shared-stdio /canonical/private/directory` with that client's `AXIOM_IPC_TOKEN`. On owner failure the stdio processes keep the client connections open, fail outstanding requests, reconnect, and repeat only MCP initialization. They never replay a tool request. An in-flight write returns `LIVE_WRITE_OUTCOME_UNKNOWN`; a request received while disconnected returns `LIVE_TARGET_UNAVAILABLE` without dispatch. The outcome of the earlier write may already have applied.

After an unexpected owner exit the supervisor starts a replacement with **all target access fenced**, even if the original grants allowed it. Once the trusted operator has reauthorized the board and reconnected its Agent, the process that owns supervisor stdin explicitly sends one JSON line:

```json
{"type":"authorize","requestId":"operator-chosen-id","sessionId":"the-granted-session","canvasId":"the-granted-canvas"}
```

The supervisor replies with `authorized`, `authorization-denied`, or `authorization-unavailable`, carrying the request ID. Authorization can only restore permissions already present in the original grants; it cannot add a client, board, or permission. Each writing client must then select the fresh target and complete its own successful `live_read` after authorization before each write. A read from before authorization or from another client is insufficient. Do not retry an unknown write until the actual state has been inspected and the caller makes a new decision.

The supervisor retries unexpected owner exits at most five times over its lifetime, after delays of 100, 200, 400, 800, and 1600 ms. The stdio proxy retries a lost socket at most twelve times with a 100 ms exponential delay capped at 1 s; exhaustion closes the client transport. A clean owner exit is not restarted. Send `{"type":"shutdown"}` on the supervisor's stdin, close that stdin, or terminate the supervisor normally to stop its owner; if the supervisor dies, its owner closes on the lost control channel. No detached daemon is started. A replacement does not restore a revoked board's old connection, local grant, or basis.

The package can be built locally with `npm pack`. `supervised.test.mjs` uses `AXIOM_SHARED_TEST_PACKAGE` to point to a temporary installed copy and exercises the installed bin commands with two actual MCP stdio clients and loopback simulated Agents. `ipc.test.mjs` and `real-route.test.mjs` also cover the manual owner and isolated route. These tests do not exercise a real canvas, another OS user's adversarial process, Windows, a remote network, or the release SDK artifact.
