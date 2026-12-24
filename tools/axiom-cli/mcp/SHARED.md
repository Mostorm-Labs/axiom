# Private POSIX shared Live components

These CLI-internal components are opt-in building blocks, not Native SDK APIs.
They do not start until a host constructs `Owner` or invokes `proxy_stdio` or
`supervise`. The existing CLI entry point does not yet wire these components.

`Owner` requires a canonical absolute directory owned by the current uid and
inaccessible to other users. It holds an exclusive kernel `flock` for its
lifetime and owns a mode-0600 Unix socket. It supports at most 32 simultaneous
clients, 8 MiB frames, and a five-second authentication deadline. Grants and
unique secrets are supplied by the trusted host, not by MCP arguments. Keep
secrets out of command arguments and logs. This boundary excludes other OS
users; it does not isolate hostile processes under the same account. Keep the
private directory, lock file, and socket unchanged while the owner is active.

`Owner::Dispatch` receives parsed JSON-RPC on a separate thread for each
authenticated connection, in that connection's request order. The host must
provide a thread-safe MCP route. Discovery results must be filtered through
`Session::allow(target, "read")`; reads must use `begin_read` and call
`finish_read` only after a successful, still-authorized Registry response;
writes use `begin_write(target)` and revocations require
`allow(target, "revoke")` immediately before dispatch. A write consumes that client's successful read of the exact
session, canvas, and connection. A new authorization epoch invalidates prior
reads, including reads that were in flight during authorization. Registry
identity, basis, capability, and in-flight checks remain independently required.
The task 80 `Tools` route checks write permission both before dispatch and when
the response arrives. Its per-call policy callback should retain a local
`WriteTicket`: use `begin_write` on the first write check and `validate_write`
on the second. Discard the ticket when that call returns; never reuse it for
another call. See `test_shared_tools.cpp` for the adapter. The simpler
`allow(target, "write")` consumes a read and is suitable only for a single
check, not for both checks in that route.
Never use a global selected target. Dispatch callbacks must finish in bounded
time; `stop()` shuts down client sockets and waits for callbacks. Calling
`stop()` or destroying the owner inside a callback is unsupported.

`proxy_stdio` reconnects a disconnected client up to twelve attempts, with
100 ms exponential delay capped at one second. It repeats only MCP initialize
and the initialized notification. It never resends a tool call: an outstanding
write receives `LIVE_WRITE_OUTCOME_UNKNOWN`, and a call received while
disconnected receives `LIVE_TARGET_UNAVAILABLE`. Reconcile the actual state
before choosing a new write. The caller supplies input/output descriptors and
must arrange SIGPIPE handling; secrets must arrive out of band.

`run_supervisor` in `shared_host.hpp` starts the executable with `posix_spawn`
and the owner's private control, status and fenced options. The caller passes
an absolute executable path and owner arguments, without secrets; the child
inherits the environment. The factory receives `fenced=false` for
the first child and `true` for every replacement. A replacement must construct
its owner fenced, reconnect Agents under fresh target identities, and only
restore originally granted boards on an explicit trusted `authorize` control
message. `run_owner` constructs the IPC owner and calls the host's loopback
startup callback only after acquiring the exclusive owner lock. It emits
readiness with the actual loopback port, processes authorization and closes
the loopback listener through the host's stop callback while the lock is still
held. It then stops and joins IPC callbacks before returning to the host on
control EOF or shutdown. The supervisor forwards validated
control messages, restarts at most five times with 100/200/400/800/1600 ms
delays, and waits up to two seconds for shutdown before killing and reaping the
child. The supervisor must start before application threads, and the host must
set close-on-exec on unrelated descriptors. The existing CLI still needs to
wire these internal entry points.

Standalone tests use the locked nlohmann-json 3.12.0 include directory:

```sh
c++ -std=c++20 -pthread -I"$JSON_INCLUDE" tools/axiom-cli/mcp/shared.cpp tools/axiom-cli/mcp/test_shared.cpp -o /tmp/axiom-shared-test
/tmp/axiom-shared-test
c++ -std=c++20 -pthread -I"$JSON_INCLUDE" tools/axiom-cli/mcp/shared.cpp tools/axiom-cli/mcp/shared_proxy.cpp tools/axiom-cli/mcp/test_shared_proxy.cpp -o /tmp/axiom-shared-proxy-test
/tmp/axiom-shared-proxy-test
c++ -std=c++20 -pthread -I"$JSON_INCLUDE" tools/axiom-cli/mcp/supervisor.cpp tools/axiom-cli/mcp/test_supervisor.cpp -o /tmp/axiom-supervisor-test
/tmp/axiom-supervisor-test
```

`test_shared_registry.cpp`, `test_shared_tools.cpp` and
`test_shared_websocket.cpp` are isolated integration fixtures for task 80's
Registry, route and WebSocket commits. They test staged registration, route
authorization and revocation with a simulated Agent; the WebSocket fixture
uses an actual 127.0.0.1 HTTP upgrade and WebSocket frames. The proxy process
failure test uses a simulated owner. These fixtures do not establish integrated
CLI startup, browser interoperability, TLS transport, or release packaging.
