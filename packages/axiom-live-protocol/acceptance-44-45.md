# Live RPC P0 integration evidence: Orca tasks 44 and 45

`packages/axiom-mcp/test/live-rpc.test.ts` tests the real A server with a
simulated Agent. It covers one in-flight request per target, definitely
undispatched busy requests, revocation, unknown writes, retained timeout slots,
late responses, and mandatory fresh reads and full-basis comparison. Run it
with the rest of the MCP regressions using `npm test` in `packages/axiom-mcp`.

`packages/axiom-mcp/test/live-ab-contract.mjs` tests the actual A Server and
the current integrated B Agent over loopback with a simulated Controller. Run
`npm run test:contract`; it loads `packages/axiom-live/index.mjs` from the
integrated checkout by default, or uses an explicit `AXIOM_LIVE_AGENT_PATH`.
No Git history or old revision is required. If the Agent is not integrated,
the command fails with a setup error rather than claiming an integration pass.

The acceptance tests assert that an in-flight duplicate is not dispatched,
revocation blocks new work, a disconnected write is not replayed, stale basis
requires a read, duplicate Agent request IDs do not execute twice, a
structured stale failure requires a read, and local Agent revocation fences
queued work. The duplicate and structured stale tests inject messages directly
into the loopback server socket to exercise Agent behavior independently; the
normal A call path generates distinct IDs and never queues. Test failures are
failures, including when run against an older Agent that lacks these fences.

Historical observation: against B commit
`00e7fb2992026dabf82c762d71b3bf692dabc597`, both Agent-specific tests failed:
that revision executed duplicate request IDs twice and did not require a read
after a structured stale result. A earlier implementation could send multiple
requests to the Agent, allowing a queued request to enter the Controller before
the Agent observed a server-side revoke. The current server rejects the second
request before dispatch, but cannot cancel a request already sent.

Reverification with B commit `d8ace5fd9d37e62adbcdb30130dd8aaf406f96b5`,
extracted to an isolated temporary file and passed through
`AXIOM_LIVE_AGENT_PATH`, passed all six current A/B contract tests. In
particular, duplicate ID injection did not execute a write twice, a structured
stale result blocked a write until reread, and server/local revocation tests
did not dispatch queued work. A's eleven MCP tests and four MCP packaging tests
also passed with the local source-only SDK test setup.

The Controller is simulated. These checks do not establish actual Runtime or
browser/WASM behavior, SDK commits, persistence, presentation, atomic patch,
or production packaging. A maps dispatched Agent write errors conservatively
to an unknown write result, even if the Agent knows a particular rejection.
