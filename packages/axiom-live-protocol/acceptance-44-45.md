# Live RPC P0 integration evidence: Orca tasks 44 and 45

The executable evidence is `packages/axiom-mcp/test/live-ab-contract.mjs`.
It starts the actual A `LiveRpcServer` over a loopback WebSocket and runs B
Agent commit `00e7fb2992026dabf82c762d71b3bf692dabc597` with an instrumented
simulated Controller. It fetches that exact source from the local Git object
database into a temporary directory, or accepts `AXIOM_LIVE_AGENT_PATH` for a
separately supplied Agent. It does not alter B's worktree. Run from
`packages/axiom-mcp` after installing dependencies: `npm run test:contract`.

Observed with the pinned B revision, all seven tests passed:

| Case | Evidence and boundary |
| --- | --- |
| Stale basis | A simulated SDK throws `STALE`; B emits a safe SDK code and blocks another write until a read. A maps both write errors to `LIVE_WRITE_OUTCOME_UNKNOWN`, including the known rejection. A fresh read and a deliberate write succeed. |
| Disconnect and reconnect | A write already admitted to the simulated Controller commits after disconnect; A reports unknown. B reconnects under a different connection ID, refuses a write before a new read and does not replay the old write. |
| Server revoke | A fails pending calls, removes the target and refuses re-registration in that process. Once B observes closure it does not start queued SDK work, but an admitted call may still commit. |
| Revocation race | With delayed delivery of the close event, a request sent before A revoked the target entered the Controller after server revocation. Server-only revocation cannot instantly fence Agent-side queued requests. |
| Local Agent stop | B's `stop()` immediately blocks queued work and reconnection; a Controller call already admitted may complete. The host must apply local revocation for a user's revoke or board change. |
| Structured stale result | A simulated SDK returns a partial result with `failed.code=STALE` and `outcome=rejected`; B forwards it but does not require a read before the next write. The actual SDK still owns basis validation. |
| Duplicate ID | Test-only injection sends two same-ID patch requests through the actual server socket; B executes both against a permissive simulated Controller. A generates different IDs through its public call path and ignores a repeated response to a settled call. IDs correlate responses and are not deduplication or idempotency keys. |

The revocation race, structured stale result and duplicate request behavior
are integration findings for B, not claims of once-only execution. Do not
automatically retry writes. This evidence uses neither the actual Runtime nor
browser/WASM, does not prove an SDK commit, and does not verify persistence,
presentation, atomic patch, or production packaging.
