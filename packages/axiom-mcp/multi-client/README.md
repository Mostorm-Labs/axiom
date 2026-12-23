# Shared local Live owner

This separate, opt-in entry requires the `registerLiveRpcTools(server, rpc, policy)` integration from the P1 session-routing change and a matching built `dist` directory. It does not alter the ordinary file or Live stdio entry points. The owner holds one `LiveRpcServer`; each stdio process connects to it over a Unix-domain socket. The routing module still owns target identity, capabilities, basis, in-flight fencing, and write receipts. This candidate is not yet included in the npm package's `files` or `bin` list.

Use a private, existing, absolute, canonical directory owned by the current user with mode `0700` (on macOS resolve `/tmp` or `/var` symlinks). Node 22.14+ and Python 3 with `fcntl.flock` are required. Only POSIX was implemented; Windows named pipes and ACLs are not implemented. The IPC socket is mode `0600`, and a kernel lock serializes owners and allows a new owner to remove the old socket after a crash. The directory and lock must remain private and must not be replaced while in use. This is a same-account boundary: another process with the same OS identity may be able to inspect process memory or environment and is not isolated by these permissions.

Provide `AXIOM_LIVE_TOKEN` and `AXIOM_SHARED_GRANTS` through a trusted process environment. The latter is a JSON array of grants, each with a unique secret `token` of at least 32 bytes and a `targets` array of `{sessionId, canvasId, permissions}`. Permissions are explicit `read`, `write`, and `revoke`; absent grants deny access. The grant identifies the permitted board; every call still supplies and validates the full current `{sessionId,canvasId,connectionId}`. Supply a separate secret to each client through `AXIOM_IPC_TOKEN`; do not put secrets in arguments, logs, or the shared directory. Start the owner with:

```sh
node multi-client/owner-cli.mjs /canonical/private/directory 4187 http://localhost:5173
```

Start each MCP client's stdio command with `node multi-client/stdio.mjs /canonical/private/directory` and that client's `AXIOM_IPC_TOKEN`. The owner prints its loopback port to stderr. The origin must be exact, and Agents still require their own explicit grant and the out-of-band Live token. No remote listener, discovery or persistent grants are introduced. IPC clients cannot add their own grants. The registration function must filter listings and check the policy again for each operation; the owner fails to start if that function is unavailable.

On owner exit the clients terminate their IPC sessions; an unresolved write returns `LIVE_WRITE_OUTCOME_UNKNOWN` and is never automatically replayed. Start a new owner with fresh credentials and explicitly reauthorize/reconnect the Agent. Clients must reconnect, select the new target triple and read a fresh basis before deciding whether to issue another write. An unknown write may already have applied. Neither a read nor a Runtime result implies presentation or persistence. Takeover is explicitly started; this entry does not supervise or automatically restart an owner.

Run the isolated tests from `packages/axiom-mcp` after installing the package's test dependencies:

```sh
node --test multi-client/*.test.mjs
```

The tests use a simulated route by default. To test a committed session-routing candidate in an isolated temporary copy, set `AXIOM_P1_RPC_SOURCE` and `AXIOM_P1_TOOLS_SOURCE` to its `live-rpc.ts` and `live-stdio.ts` files and set `AXIOM_P1_EXPECT_SESSIONS=1`. The integration test launches the actual owner CLI, two MCP stdio clients and loopback simulated Agents. It does not exercise a physical canvas, another OS user, Windows, packaging, or a remote network.
