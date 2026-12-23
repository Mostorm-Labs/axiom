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
the current CLI does not expose a trusted TLS listener, shared-process proxy,
or a user-facing pairing flow. Non-macOS Live builds require explicit CMake
opt-in and OpenSSL Crypto for the WebSocket upgrade; ordinary offline builds do
not add an OpenSSL dependency. The native executable itself has no Node or
Python runtime dependency.
