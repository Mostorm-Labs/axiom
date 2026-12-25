# W12 session authorization verification

The source-profile Headless owner keeps the existing Native Runtime and W5
store as the document and checkpoint owners. Its facade calls, project export,
and managed import now retain the authorization epoch at submission. A new
grant cannot admit an old queued call. A write revoked before dispatch is
rejected; one revoked after dispatch fences the owner and retains a pending
checkpoint for inspection. This adds no public SDK ABI or shared command
contract. The host must still fence and drain the old writer, inspect an
unknown result, and deliberately decide whether to issue a new write.

`owner-authorization.test.mjs` uses the real Native Runtime and the W6 AXMB
fixture with three resources. It interrupts authorization at the queue,
pending-marker, and completed-Runtime boundaries. It verifies no old queued
write/import/export runs under a new grant, an undispatched write leaves the
document unchanged, and an admitted write's checkpoint and resources can be
inspected while restart remains fenced. The multiboard Gateway test uses two
real documents with identical display names, writes only one, rejects foreign
and stale bases, revokes its old route, reconnects, and reads before writing.
The existing W6 managed-owner and Headless tests cover explicit managed import,
exclusive directory locks, stale leases and file versions, external source
preservation, handoff, interrupted publication and resource readback.

Run with a matching macOS Native development SDK and fixture:

```sh
export AXIOM_W5_NATIVE_SDK="$PWD/out/w12/native-sdk"
export AXIOM_W6_NATIVE_SDK="$AXIOM_W5_NATIVE_SDK"
export AXIOM_W6_PROJECT_SAMPLE="$PWD/verification/w6-project/fixtures/axis-web.axiom"
node --test --test-concurrency=1 \
  verification/w12-sessions/owner-authorization.test.mjs \
  verification/w6-project/native-roundtrip.test.mjs \
  verification/w6-project/managed-owner.test.mjs \
  packages/axiom-mcp/test/headless-multiboard.test.mjs \
  packages/axiom-mcp/test/headless-gateway.test.mjs \
  packages/axiom-mcp/test/headless-project.test.mjs \
  packages/axiom-mcp/test/headless-service.test.mjs
```

The MCP integration tests additionally need the package's declared Node
dependencies and built `dist`. A skipped test is not evidence. These tests use
cooperating local writers and fault injection; they do not establish behavior
under power loss, hostile same-account writers, cloud persistence, or other
platforms. A fresh read alone does not prove an earlier in-flight operation
has stopped. The default MCP remains unchanged.
