# Native Live loopback candidate

The existing `axiom mcp` file/draft tools remain available and create no Live
listener by default. On macOS builds with `AXIOM_CLI_LIVE=ON`, a client can
explicitly enable the loopback bridge:

```sh
AXIOM_LIVE_TOKEN='<at least 32 unpredictable bytes>' \
  axiom mcp --live-port 4187 --live-origin 'https://example.test' --live-read-only
```

The listener binds only `127.0.0.1`; port 0 requests an ephemeral port printed
to stderr. The origin must exactly match the browser's Origin and the credential
is passed out of band to its Agent, never in a URL. Omitting `--live-read-only`
gives this single local MCP client write and revoke permissions on all registered
targets. Treat the environment and process as trusted. This mode is not a
shared service, remote access, TLS, device pairing or a persistent grant store.
The Agent uses the public Web SDK; this bridge holds no document state.

`live_sessions` and `live_targets` expose only current connections. Names are
untrusted labels; use the full target from `live_select` on every operation.
Read the current connection before each write and supply the full basis. Each
attempted dispatched write consumes that read. A busy, missing-read, basis or
capability error occurs before dispatch; a timeout, disconnect or Agent error
on a dispatched write has an unknown outcome and must not be automatically
replayed. Reconnect requires a new target and fresh read. Revocation closes the
connection but cannot recall a write already admitted by the Agent. Atomic
patch is offered only when the Agent advertises that capability. Runtime commit
is distinct from presentation and durability.

The server bounds active connections at 16, total handles per process at 4096,
registration at five seconds, client messages at 12 MiB, and PNG payloads at
8 MiB; it rejects fragmented WebSocket messages. It uses an exact Origin and
out-of-band token, but provides no TLS and is not intended for LAN exposure.
The C++ trusted transport and per-client policy interfaces are internal seams;
the current CLI does not expose a trusted TLS listener or a user-facing pairing
flow. Non-macOS Live builds require explicit CMake
opt-in and OpenSSL Crypto for the WebSocket upgrade; ordinary offline builds do
not add an OpenSSL dependency. The native executable itself has no Node or
Python runtime dependency.

## Shared owner and proxies

For local multi-client use, an explicit supervisor starts the listener and
private IPC owner. Supply a canonical directory owned by the current user with
mode 0700, an `AXIOM_LIVE_TOKEN` for the browser Agent and an
`AXIOM_SHARED_GRANTS` JSON array via the supervisor's private environment. Each
element has `token` and `targets`; each target specifies `sessionId`,
`canvasId`, and explicit boolean `read`, `write`, and `revoke`. Tokens must be
independent, unpredictable strings of at least 32 bytes. A minimal example of
the configuration shape (placeholders only) is:

```json
[{"token":"REPLACE_WITH_32_OR_MORE_RANDOM_BYTES","targets":[{"sessionId":"session","canvasId":"canvas","read":true,"write":true,"revoke":false}]}]
```

Start `axiom mcp --shared-supervisor --shared-directory <dir> --live-port <port>
--live-origin <exact-origin>` with that environment. Its stdin/stdout carry
supervisor control and status JSON lines, not MCP. On startup it emits a ready
status containing the actual port and owner PID. For each MCP client start
`axiom mcp --shared-proxy --shared-directory <dir>` with its own
`AXIOM_SHARED_TOKEN`; the proxy uses stdin/stdout for MCP and reconnects to a
replacement owner without replaying calls. IPC prevents access by other user
accounts, not a hostile process running as the same account.

After a crash, the supervisor starts a fenced owner. An operator must send
`{"type":"authorize","requestId":"1","sessionId":"...","canvasId":"..."}` to its control
stdin before the original granted board can be accessed again. The Agent must
reconnect with a fresh target and each client must read a fresh basis. A write
interrupted in flight has an unknown outcome. The supervisor stops its owner
when the control channel closes; its role does not expose TLS or pair devices.
