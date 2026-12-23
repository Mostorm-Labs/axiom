# P1 pairing policy candidate

This document proposes an integration boundary. The accompanying policy is an
in-memory simulation, not a TLS stack, credential store, remote service, or
production security boundary. It does not connect to the Demo or change P0.

Remote access starts disabled. A platform transport must establish an encrypted
connection and authenticate both endpoints using a maintained TLS stack. The
transport must validate the peer credential and prove possession before it
hands a stable identity to the policy; the identity must come from that verified
credential, never from a JSON field, display name, Origin, or shared P0 token.
The pairing UI must let the user explicitly confirm the actual identities of
both endpoints through a trustworthy out-of-band channel before either side
accepts the pair. A production design must specify credential issuance, storage,
rotation, expiry, compromise, revocation across restarts and recovery before
remote access is enabled. These details are not supplied by this prototype.

`createPairingPolicy` takes a trusted asynchronous `authenticate(connection)`
adapter returning `{identity, active}` after authentication. `identity` is an
exact stable string derived from the verified credential; `active()` must
synchronously return true only while that authenticated connection is usable.
`observe` calls this adapter and returns an opaque candidate; it does not pair
or grant a board. A user decision invokes `pair(candidate)`, yielding opaque
device and connection handles. `grantBoard(device, board)` is a separate
explicit user action for each board. Board IDs must identify a host-owned board
in its session, such as an unambiguous encoding of session and canvas IDs;
names and client-selected defaults must not identify boards.

The route owner must call `authorize(connection, board)` for every new dispatch,
and validate the exact current `{sessionId,canvasId,connectionId}` in its own
route. A grant is device-specific and does not create a route, mutate Runtime
state, provide a basis, or grant another board. `revokeBoard` fences subsequent
dispatch for that board. `revokeDevice` removes all grants and fences the device.
The transport and route owner must also close the affected connections or
registrations; this policy alone cannot do so. A call already admitted may
finish, and disconnect after dispatch makes the write outcome unknown.

On disconnect `disconnect` invalidates that connection handle. A previously
paired identity can `reconnect` only after a new authenticated `observe`;
the replacement invalidates the previous handle. The route must issue a new
connectionId, require explicit target reselection and a fresh read, and never
replay an unknown write. The SDK must still validate the complete basis. Policy
state is memory-only and is lost on process exit, so persistent pairing and
revocation are explicitly unimplemented. `close` fences all outstanding handles
and in-progress authentication attempts.

The tests use fake authentication results. They do not verify certificates,
prove control of a key, exercise RN Windows credential APIs, prevent callers
from bypassing the simulation, or implement the required adapter into 49's
route. Production use is prohibited until the trusted adapter and route fence
are implemented and verified as one boundary. Existing P0 loopback binding,
exact Origin and token validation, as well as file mode, remain unchanged.
