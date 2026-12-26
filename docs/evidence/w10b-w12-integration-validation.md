# W10B integration with W12 sessions

The retained candidate packages and Windows receipt remain for clean product
source `e9c8bfa4af681ff7f34978ee4f5573715bd18e85`; see
[w10b-e9-candidate-validation.md](w10b-e9-candidate-validation.md). They were
not rebuilt at the integration commit and must not be labelled as built from
it. The task branch merge `ee135f7c1180e9ac1650e42eaba5fc3151ac285c` has
parents `1311c9063bf8384ba25b6cadd6e81302b07b22b0` and latest fetched
integration `765ad56faf31bb89a064cdc1722988516cf201ad`, including W10A and
W12. Its W12 changes are in the opt-in private Headless owner, not a new
public Native ABI or default MCP entry.

On macOS arm64, with the installed e9 Native SDK and W6 project fixture,
Node 24.19.0 ran the seven W12/W6/Headless suites listed in
`verification/w12-sessions/README.md`: **18 passed, zero skipped or failed**.
These include real two-document isolation, per-session grants, queue and
revocation fencing, pending and completed checkpoint handling, managed import,
restart, stale leases, concurrent writers, and interrupted publication. The
source SDK and fixture were unchanged, and these results cover macOS only;
they do not establish power-loss behavior, hostile same-account writers or
cloud persistence.

Web command-contract vectors passed 2 tests; the extracted e9 macOS Native
CLI passed the cross-entry C1/W0 contract suite. The native platform build
boundary checker passed, and 24 semantic/public and CI boundary tests passed.
The integrated TS MCP build, test and contract checks consumed the e9 Web SDK
ZIP; the resulting npm tarball SHA-256 was
`750429434d2a4b9940bee014d9d0932eae5e1d1ddfad25209126498847b31040`, identical
to the e9 candidate, with the same root export and CLI entry and no private
`headless` or test directory in the archive. This checks packaging and the
macOS Runtime path; it is not a new Windows, iOS or Android Runtime execution.

Logs and independent dependency directory are retained at
`/Users/qing/orca/artifacts/axiom-w10b-w12-integration`. The initial offline
`npm ci` preparation could not resolve the unpublished SDK from cache
(`npm-ci.log`); a separate dependency directory used the retained local e9
SDK tarball and locked package dependencies, and the subsequent real tests
passed. An initial platform boundary invocation lacked the required `--root`
argument (`platform-boundary.log`); the correctly invoked checker passed
(`platform-boundary-verified.log`). The earlier W10A real-browser module
`ERR_CONNECTION_RESET` remains a failure recorded separately in
[w10b-e9-candidate-validation.md](w10b-e9-candidate-validation.md); do not
conclude the cause or assert that it is fixed.

Reproduce the core session checks from a checkout of the integration commit:

```sh
export AXIOM_W5_NATIVE_SDK=/Users/qing/orca/artifacts/axiom-w10b-e9c8bfa4/native-macos-sdk
export AXIOM_W6_NATIVE_SDK="$AXIOM_W5_NATIVE_SDK"
export AXIOM_W6_PROJECT_SAMPLE="$PWD/verification/w6-project/fixtures/axis-web.axiom"
.deps/emsdk/node/24.19.0_64bit/bin/node --test --test-concurrency=1 \
  verification/w12-sessions/owner-authorization.test.mjs \
  verification/w6-project/native-roundtrip.test.mjs \
  verification/w6-project/managed-owner.test.mjs \
  packages/axiom-mcp/test/headless-multiboard.test.mjs \
  packages/axiom-mcp/test/headless-gateway.test.mjs \
  packages/axiom-mcp/test/headless-project.test.mjs \
  packages/axiom-mcp/test/headless-service.test.mjs
```

The MCP package needs its declared dependencies and built `dist`. The local
package test used `python3 -m tools.ci.test_mcp_sdk` with the retained e9 Web
ZIP and full e9 revision, producing the compared tarball under `mcp-repeat/`.

At the last check PR 238 remained open with its hosted iOS bundle queued; its
changes were not merged into this tree. Once it actually merges, fetch the new
integration base and revalidate its actual merge tree against the frozen e9
SDK with the original cold-start and concurrent-browser assertions, retaining
all failures. Old head `1311c9063` verify run
[51733525311](https://github.com/Mostorm-Labs/axiom/actions/runs/51733525311)
ended with mac_host and iOS bundle cancelled and dependent gates failed;
capacity was reported as the cause, and no old run was cancelled or rerun by
this task. Current head CI and review still need their own result before merge.
