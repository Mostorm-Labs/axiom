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
-32602 and -32603 have their standard meanings. Use -32001 for denied/revoked,
-32002 for target unavailable/stale connection, -32003 for unsupported
capability, -32004 for limit exceeded, -32005 for operation timeout and -32006
for an unknown write outcome. Error details MUST NOT include credentials.
On disconnect or timeout after a write has been dispatched, the result is
unknown even if it may have committed. Never replay it automatically; reconnect,
select the new connectionId and read a fresh basis before any deliberate retry.
On server revocation deny new calls and close the connection; requests already
sent to the Agent may still enter the SDK until the Agent observes closure,
and already admitted SDK operations may complete. The host must revoke its
local Agent grant as well when the user revokes access or changes the board.
A Runtime commit is not presentation or durability.

The server generates a fresh request ID per call. IDs correlate responses;
they are not idempotency keys, and v1 does not guarantee deduplication if a
sender repeats an ID. A sender MUST NOT replay a write or reuse an outstanding
ID. A late or duplicate response to an already settled request is ignored.

The listener binds only 127.0.0.1. Limit frame/message size, request rate,
connections, outstanding requests and screenshot size; do not log payloads or
credentials. No remote/LAN access or TLS is claimed. Consumers supply the token
out of band, e.g. a private environment variable, never a URL query string.
