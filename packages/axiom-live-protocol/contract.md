# Axiom Live RPC v1 (P0 integration contract)

This is an integration candidate, not a semantic schema or an SDK ABI. The
browser Agent connects to an explicitly enabled loopback WebSocket server; the
stdio MCP server routes calls to that Agent. The Agent calls its existing public
SDK controller. The Runtime remains the only document and Operation owner.

Each WebSocket text frame is one JSON-RPC 2.0 object, with a string or integer
id. No batches, binary frames or notifications are required in v1. The first
message, within five seconds, MUST be `session.register`. The HTTP Origin MUST
match an explicitly configured exact allowed origin; missing or `null` origins
are rejected. The register request contains `{protocol:"axiom-live/1",token,
sessionId,canvasId,generation,capabilities}`. token is an out-of-band shared
secret and MUST NOT be logged or stored in fixtures; sessionId and canvasId are
nonempty opaque strings identifying the user-authorized target. generation is a
fresh opaque string for each Agent connection, not the Runtime generation.
capabilities is an array containing supported scene method names. The server
replies `{connectionId}` with a fresh opaque identifier. A newer registration
of the same session and canvas supersedes the old connection. Register is never
relayed to the SDK. The configured credential grants access only to this local
server and explicitly registered target, not discovery of other Runtime state.

Registration may additionally contain `sessionName` and `canvasName`, each a
string of at most 256 UTF-16 code units. They are optional, untrusted display
labels, may be empty or identical, and MUST NOT be used for identity, routing,
authorization, or secret material. Older Agents may omit both. A session exists
in the live listing while at least one of its canvases is connected; closing a
connection removes that canvas, and reconnecting registers it with a fresh
connectionId. This listing is transient and is not document or storage state.

`live_sessions` groups currently connected registrations by sessionId and returns
`[{sessionId,canvases:[{target,capabilities,sessionName?,canvasName?}]}]`.
Capabilities are the Agent's declarations, not a guarantee of permission or
success; the server's read-only policy and host grant still apply. `live_select`
accepts `{target}` and returns a copy of that exact current target after
validation. It sets no process-wide current board: every operation still needs
the complete returned target. A stale, unknown, or revoked selection is rejected;
after reconnect the client must list and select the new connection and read a
fresh basis. `live_targets` and all v1 operations remain available.

MCP clients select the target by `{sessionId,canvasId,connectionId}`. Every
server-to-Agent request uses the corresponding JSON-RPC method and params
`{target:{sessionId,canvasId,connectionId}, ...}`. The Agent MUST reject a
target from another connection. `scene.read` and `scene.screenshot` take no
additional fields; `scene.import` takes `{basis,scene}`; `scene.patch` and
`scene.patchAtomic` take `{basis,changes}`. Return the SDK value unmodified;
for screenshot use `{mimeType:"image/png",data:<base64>,width,height,generation}`.
Basis is an opaque complete SDK value, never reconstructed or narrowed by RPC.
The Agent advertises `scene.patchAtomic` only if its SDK actually guarantees
atomicity. Ordinary scene.patch and import may return a partial result.

JSON-RPC errors have `{code,message,data?}`. Codes -32700, -32600, -32601,
-32602 and -32603 have their standard meanings. Use -32001 for access denied,
-32002 for unavailable, revoked or stale target, -32003 for unsupported
capability, -32004 for limit exceeded, -32005 for operation timeout and -32006
for an unknown write outcome. Error details MUST NOT include credentials.
The server dispatches at most one request per target at a time and does not
queue. Additional calls return `LIVE_BUSY_NOT_DISPATCHED`; they are known not
to have reached the Agent. Every write requires a successful `scene.read` on
the current connection and the exact complete basis it returned. A dispatched
write consumes that read, regardless of success, rejection, error or unknown
outcome; a later write requires another read. Missing read and mismatched basis
return `LIVE_READ_REQUIRED_NOT_DISPATCHED` and
`LIVE_BASIS_MISMATCH_NOT_DISPATCHED`, respectively. These errors are known to
occur before dispatch and do not imply a Runtime result.

On disconnect or timeout after a write has been dispatched, the result is
unknown even if it may have committed; the MCP error is
`LIVE_WRITE_OUTCOME_UNKNOWN`. Agent-side write errors are also conservatively
reported as unknown. A timed-out request retains the target's in-flight slot
until its late response or connection closure; a late response does not become
a fresh read or change the caller's unknown result. Never replay a write
automatically. Reconnect, select the new connectionId and read a fresh basis
before any deliberate retry; a read alone does not prove that an old admitted
operation has stopped, so the SDK must still enforce basis and commit checks.

Server revocation immediately blocks new dispatch and closes the connection;
there is no server queue. An already dispatched request cannot be recalled,
may still enter the SDK until the Agent observes closure, and may complete
afterwards. The host must revoke its local Agent grant as well when the user
revokes access or changes the board. Revoked targets, unknown targets and old
connection IDs all return `LIVE_TARGET_UNAVAILABLE` before dispatch, hiding
whether a target exists or was revoked. A Runtime commit is not presentation
or durability.

The server generates a fresh request ID per call. IDs correlate responses;
they are not idempotency keys, and v1 does not guarantee deduplication if a
sender repeats an ID. A sender MUST NOT replay a write or reuse an outstanding
ID. An Agent MUST reject or suppress duplicate request IDs without executing a
write twice; it MUST require a new read after a structured `STALE` failure or
other outcome requiring reconciliation. A late or duplicate response to an
already settled request is ignored.

The listener binds only 127.0.0.1. Limit frame/message size, request rate,
connections, outstanding requests and screenshot size; do not log payloads or
credentials. No remote/LAN access or TLS is claimed. Consumers supply the token
out of band, e.g. a private environment variable, never a URL query string.
