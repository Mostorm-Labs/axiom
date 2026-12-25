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

The additive `document.basis`, `document.createShape` and `document.transform` capabilities operate
on the existing SDK Controller without exporting Scene JSON. This permits a
bounded shape creation even when a full project contains images or other
content outside the Scene subset. `document.basis` takes only `{target}` and
returns `{basis,index,resources}`. The index contains object IDs and kinds;
the resource summary contains manifest IDs, kinds, lengths, revisions and
hashes, never resource bytes or live tokens. The Agent reads twice and rejects
if generation or resource manifest changes during the summary. For a hierarchy
that the SDK's root-only index cannot enumerate, the result instead contains
`index:null` and `indexStatus:"unsupported"`; the basis and resource summary
remain available. When supported, `visibleIndex` separately reports the visible
scene IDs and kinds at the same generation; it is not a complete canonical
index. Callers may also use an independently known object ID.
`document.createShape` takes `{target,basis,shape}` where
`shape` has a nonzero caller-supplied 128-bit `objectId`, a supported shape
kind, bounds and optional style. The Agent compares every basis identity and
generation field against a fresh Controller read, then supplies the generation
and object ID to `createShape`; the Runtime is the final admission and commit
owner. `document.transform` accepts a bounded unique list of object IDs and a
six-number affine matrix and delegates to the SDK `transformObjects` path.
Project and Scene reads are distinct per-session write fences: a project
write needs a fresh `document.basis`, while Scene writes still need `scene.read`.

The optional `document.intentBegin`, `document.intentRead`,
`document.intentFinish`, `document.intentPreview`, `document.intentTransform`
and `document.intentInsert` capabilities use the SDK grouped edit contract in
`sdk/api/scene-json.md`. The Agent advertises them only when the matching SDK
and all required Controller methods are available. Each request carries the
complete fresh project basis, the Runtime group identity, and a host-derived
`scopeEpoch` (the owner’s decimal string, or an Agent-generated decimal token
for the current activation when the owner does not supply one).
Preview and mutations additionally carry a batch identity and typed transform
or root shapes. Preview requires write permission even though it does not
commit; receipt reads require read permission. Each request consumes the fresh
project basis. The Agent checks authorization and the owner epoch before and
after dispatch; an admitted write can still finish after revocation.

The TypeScript MCP adapter binds caller-selected group IDs to private random
Runtime IDs per MCP session and logical target. A different MCP session cannot
use or query the group merely by guessing the caller ID. Reconnection requires
a newly selected target and basis; a changed owner authorization epoch fences
old groups. Hosts without a scope epoch must stop the Agent when consent is
withdrawn or the board changes. A lost write response remains unknown: after
the old request settles or disconnects, reselect, read a fresh basis and query
the session-owned group. Never replay automatically. The receipt survives
History pruning while that Runtime lives; it is not persisted across Runtime
restart, and an unavailable receipt does not prove an earlier write absent.

When a trusted exclusive owner supplies managed-project capabilities, it may
advertise `document.managedInfo` and `document.managedSave`. The former returns
the managed ID, document ID, saved revision and content hash, or
`{status:"saveAsRequired"}` for an external document. The latter requires that
stamp and the client's fresh project basis. A version mismatch detected before the file write
returns `{status:"conflict"}`; a successful result is the next stamp. The
owner keeps its active lease private and validates it at publication. Each
Gateway session still needs its own read and write grant. A transport error
after dispatch remains an unknown outcome and must not be replayed.
Each attempted write consumes its matching read. This is not a general project
object-editing API and does not itself open or save a file. A returned commit
is not a cloud acknowledgement; the W5 Headless owner returns after its local
checkpoint, whereas a browser Controller has no implied durable save.

JSON-RPC errors have `{code,message,data?}`. Codes -32700, -32600, -32601,
-32602 and -32603 have their standard meanings. Use -32001 for access denied,
-32002 for unavailable, revoked or stale target, -32003 for unsupported
capability, -32004 for limit exceeded, -32005 for operation timeout and -32006
for an unknown write outcome. Error details MUST NOT include credentials.
The server dispatches at most one request per target at a time and does not
queue. Additional calls return `LIVE_BUSY_NOT_DISPATCHED`; they are known not
to have reached the Agent. Scene writes require a successful `scene.read` and
document writes require a successful `document.basis` on the current
connection, with the exact complete basis it returned. A dispatched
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

## Opt-in trusted transport adapter

An embedding host may call `rpc.enableTrustedTransport(policy)` exactly once;
the default server has no such registration entry and no additional listener.
This is a host-code trust boundary, not an RPC method or a TLS implementation.
The trusted host owns authentication, pairing, socket limits, grant storage and
notification of changes. `resolve(handle)` must derive `{peerId,socket}` solely
from a verified connection handle issued by that host, never from RPC data. The
socket is an open Node `ws` WebSocket uniquely bound to that handle; one handle
and socket are used for one board. `isLive(handle)` and
`authorize(handle,{sessionId,canvasId},action)` are synchronous, return a
strict boolean, and fail closed. Actions are `register`, `read`, and `write`.
Callbacks must be bounded, non-reentrant, and reflect current device and board
grants. The host must prevent the handle from being remapped to another socket
or peer and must supply frame-size limits before socket message allocation.

After authenticating and receiving a registration, the host invokes
`adapter.register(handle,{sessionId,canvasId,generation,capabilities,
sessionName?,canvasName?})` and returns its fresh `connectionId` to that Agent.
Unknown registration properties, including self-reported identity, are rejected;
the host must not silently copy identity out of a registration into the handle.
The host should reject unexpected registration fields before invoking the
adapter and must not pass credentials to the registration DTO. The adapter
re-resolves the handle and checks its identity, socket, liveness, and register
grant before selection and every dispatch; it additionally checks the action
grant on dispatch and on response. Listing and selection check the device's
read grant as well; client-specific read filtering is supplied by
`registerLiveRpcTools`.

A session/canvas pair binds to the first verified peer for the life of the
server, including after disconnect; a different peer and the loopback listener
cannot replace it. A trusted peer cannot replace a live loopback registration.
The same peer may reconnect through a newly verified handle and receives a new
connectionId; the old connection is fenced, its in-flight writes are unknown,
and a new read is required. Pair ownership is not persisted across server
restarts; the host must enforce its durable device/board grants before any
registration. Update the authoritative grants first, then synchronously call
`revokeBoard(handle,target)`, `revokeDevice(peerId)`, `disconnect(handle)`, or
`close()` as appropriate; these close matching sockets and reject pending writes
as unknown. The peerId argument to `revokeDevice` is trusted host administration,
not an Agent-supplied RPC parameter. A grant change cannot undo admitted SDK
work, and no request is replayed. Failure to notify an in-flight disconnection
or revocation promptly can delay its rejection; a late response is checked
against current policy before it can be delivered.

### Trusted registration wire v1

For initial provisioning, client and server certificates come from a trusted
platform or a trusted CA. The device retains its private key. The host derives
identity exclusively from the verified mTLS connection; explicit pairing and a
separate board grant are also required. RPC never issues credentials and JSON
identity claims are never authentication. TLS, provisioning, pairing and durable
grants remain host responsibilities.

On an already verified WebSocket, the host immediately calls
`adapter.beginRegistration(handle, {timeoutMs?, onRegistered?})`. The timeout
defaults to five seconds and is bounded at 30 seconds; the callback receives a
copy of the target after confirmation is sent and authorization rechecked. The
host must arrange pairing and board grants by its own authorized mechanism and
must call this method before any Agent frame can arrive.

The first text frame is exactly a JSON-RPC object with a nonempty string ID of
at most 128 characters, for example:

```json
{"jsonrpc":"2.0","id":"r1","method":"session.register","params":{"protocol":"axiom-live-trusted/1","sessionId":"s","canvasId":"c","generation":"g","capabilities":["scene.read","scene.patch"]}}
```

Optional `sessionName` and `canvasName` are untrusted display strings. No other
fields are accepted; identity, credential, token and connectionId fields are
forbidden. After successful registration, the host sends on the same socket:

```json
{"jsonrpc":"2.0","id":"r1","result":{"protocol":"axiom-live-trusted/1","connectionId":"fresh-opaque-id"}}
```

The target is unavailable for listing, selection or dispatch until the send
callback succeeds and the verified identity, socket, liveness and board grant
are rechecked. An invalid or denied request with a valid ID receives the uniform
error below and is closed; binary frames, invalid IDs, malformed JSON, oversized
frames and registration timeouts close without a response or a grant.

```json
{"jsonrpc":"2.0","id":"r1","error":{"code":-32002,"message":"REGISTRATION_REJECTED"}}
```

Only one registration is accepted per connection. Duplicate registration or
another Agent request after registration terminates the connection; unknown
response IDs are ignored. An unexpected frame while confirmation is pending
closes the connection. Disconnect, revoke and shutdown fence pending registrations
and in-flight operations; reconnect requires a fresh verified handle, registration,
connectionId and read. An admitted write interrupted by disconnect remains
unknown and is never automatically replayed. The older `adapter.register` is a
trusted in-process seam and must not be exposed as a network registration path
without equivalent wire and confirmation protections.

## Opt-in MCP gateway profile

The separately enabled gateway uses the trusted registration above after an
initial credential frame on the same WebSocket. Before registration the Agent
sends exactly `{"jsonrpc":"2.0","id":"authenticate","method":"session.authenticate","params":{"token":"<browser-secret>"}}`.
The gateway accepts only a configured, distinct browser credential and exact
Origin, responds with `{jsonrpc:"2.0",id:"authenticate",result:{authenticated:true}}`,
then invokes `beginRegistration`. The registration itself carries no credential
or identity claim. Its session/canvas pair must match the explicit host grant
bound to that credential and peer; duplicate configured board pairs reject.
Neither a display name nor an Agent-provided peer ID can create a grant. A
browser credential permits only its assigned board and permissions. A WebSocket
must reconnect, authenticate, register, and obtain a new connectionId after
disconnect; neither browser nor gateway replays a write.

External clients use the MCP SDK Streamable HTTP transport at `/mcp`. Every
HTTP request is authenticated, each generated MCP session is bound to its
client credential, and a separate MCP Server/transport is used per session.
Origin is validated on every request where present and Host is exact; clients
without a valid credential cannot list or use targets. Each session and full
target has its own one-use read basis in addition to the existing Live RPC and
SDK checks. The MCP client grant and browser grant must both allow the action.
Withdrawal of a browser grant fences its socket, while withdrawal of a client
grant closes its sessions and HTTP streams. An interrupted dispatched write
can still commit and is unknown to the caller. The host must also revoke the
browser's local grant, and an already admitted write cannot be recalled.

The implementation offers explicit loopback HTTP/WS and explicit TLS HTTPS/WSS
listeners. Neither is enabled by default; no credential is put in a URL. Host
identity proof, pairing, provisioned secrets, validity, secure distribution,
authorization storage, and production operational controls remain external.
The initial static credential mechanism is not MCP OAuth authorization and
does not claim OAuth interoperability or a production deployment profile. A
compromised secret or malicious script in an authorized browser origin can act
within that credential's grants. Names and IDs are routing values, not proof of
identity. See the MCP package README for limits, test commands and lifecycle.
