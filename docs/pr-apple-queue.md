# Reviewed PR Apple validation

The default is GitHub-hosted macos-15. Forks, other authors, other operators and unreviewed revisions stay there. No PR job has Actions write access. The classifier selects iOS ARM64, its optional ARM64 simulator, GT-G0-13,
native macOS and the Darwin shell checks independently. Only the approved pair
splits the hosted iOS bundle. Metadata-only edits stay on the hosted path.
A reviewed request cannot switch to hosted if approval disappears mid-flight.

## Activation and trust

Keep both variables unset until protected-main review and infrastructure approval.
The controller and worker check main protection and revision before accepting a
request. The protected worker fetches trusted main first, then checks the
Jobs API assignment before fetching reviewed code. Keep PR routing off until
the following cutover is verified by an organization administrator.

1. Follow the [Mac policy runbook](../.github/routing/README.md). Keep
   490 and 666 in Default. Each physical Mac may supply a separate clean
   execution environment registered as `axiom-pr-02` or `axiom-pr-03`.
   Never run a second agent inside the trusted account or expose its disk.
2. Protect main, variables and workflow changes. Limit the organization
   group `axiom-pr-isolated` to this repository and only
   `Mostorm-Labs/axiom/.github/workflows/pr-apple-local.yml@refs/heads/main`.
   Prove that a branch copy and PR workflows cannot schedule on either
   trusted group. If these restrictions are unavailable leave routing off.
3. Use clean single-job systems with external reset and isolation. Deny
   private network, management, metadata and signing destinations including
   IPv6 and DNS rebinding. Exclude host mounts, keychains, release credentials,
   production registration keys, caches and host sockets. Verify teardown
   on success, crash and cancellation. Do not allow a PR guest to starve
   trusted work on its physical host.
4. Install Xcode and iOS SDKs, Python 3.12, Git, Ninja, CMake and Node 22
   and 24.18.0 under /opt/axiom/node22/bin and /opt/axiom/node24/bin.
   Use common label `axiom-pr-apple` and the matching unique name as a label.
   Only register qualified environments. Set AXIOM_PR_02_ID and/or AXIOM_PR_03_ID
   to their exact distinct registration numbers. Refresh pins after replacement.
   Default IDs 490 and 666 are always rejected. Select AXIOM_PR_MAC_POLICY
   and set AXIOM_APPLE_POOL to `isolated-dual-v1` only after verification.

After reviewing all code, scripts and dependencies, a trusted administrator records the two full lowercase commit IDs as repository Actions variable AXIOM_APPLE_REVIEW in the form BASE_SHA:HEAD_SHA. This is a public approval, never a secret. Open the reviewed same-repository PR as luckievan or generate a fresh PR event as that operator. Do not rerun a reviewed attempt. Clear the approval after completion. Changes to either revision invalidate approval. The controller validates the PR path, author, triggering actor, repository, base, head, current synthetic merge and both ordered parents. The worker checks them again before fetching reviewed code. Only trusted main code receives a controller token. No PR artifacts or caches are loaded by the controller.

Each role has a separate Ubuntu controller and isolated read-only child run. The 300 seconds begin at local job creation. Assignment or execution evidence permanently prevents fallback. After a confirmed unassigned cancellation the read-only PR observer calls the existing hosted workflow for the same merge. Any ambiguity, timeout, real failure or missing result blocks the required check. Initial GET visibility failures retry at most six times. Dispatch and cancellation are never retried. Only one route may succeed. Local evidence is checked on disk and removed, with no SDK delivery, signing or artifact transfer. Existing hosted evidence rules remain unchanged.

## Validation

Run Python unittest discovery under tools/ci and Node tests in .github/routing. For a trusted drill record the parent run, merge, controller job, child creation, assignment or cancellation, runner ID, execution time and pr-gate outcome. Verify an idle guest accepts work and a naturally busy pool leaves another role queued for at least 300 seconds. Do not occupy or interrupt the machine. For a negative drill use a reviewed failing assertion and confirm no hosted substitute runs. A successful hosted-only PR does not establish a local hit or timed handoff.


## Hosted recovery and rollout checks

Before enabling local execution, check the main branch API for protection and
the expected SHA, inspect the effective branch rules and verify that only the
administrator can change approval. Inspect the organization runner group and
its selected workflows using administrator access. Missing access or missing
isolation leaves both variables unset. Verify the required branch check is
`pr-gate` and account for the Darwin job moving under `mac_host / required`.

For an ordinary hosted run, the first failed attempt waits 30 seconds after
capacity classification. Only a bot-triggered second attempt can request the
last retry after 120 seconds. Both require an open, current, same-repository
luckievan PR and unchanged main, head and synthetic merge. The controller
serializes by run and checks the attempt again after the delay. Inspect its
log for skip reasons. An old base needs a fresh PR event. Reviewed fallback
does not enter this retry loop. GitHub does not provide an atomic comparison
of the PR revision with the rerun request. Avoid manual retries during backoff.

To accept hosted recovery, compare job start times across attempts. Only the
unassigned jobs and their dependent checks should start again. Copied successes
may have new IDs. Confirm a manual retry or a failing test stops recovery.
To roll back, clear the approval and pool, drain children and quarantine PR environments,
then revert only the affected feature through main review. Inspect active
recovery runs separately since clearing local variables leaves hosted recovery on.

## Hardware and deployment boundaries

GitHub [supports physical hosts](https://docs.github.com/en/actions/concepts/runners/self-hosted-runners).
Its [JIT guidance](https://docs.github.com/en/actions/reference/security/secure-use)
requires separate attention to cleaning reused hardware. The assignment checks prove GitHub identity, not clean boot or physical
isolation. Registration and workspace cleanup alone cannot provide that proof.
On rollback keep both PR registrations offline until requalified.

For hosted recovery alone, take only `.github/workflows/pr-capacity.yml` and
`.github/routing/pr-capacity.test.cjs` on the original base. The original
`mac_host` and the reviewed workflow's `mac_host / darwin` are both recognized.
A duplicate recovery notification checks the controller title and run ID
before writing. Missing, truncated or inconsistent API results block recovery.
The check assumes visible run history and cannot make GitHub's reads and POST
atomic. No dispatch, cancellation or rerun POST is retried on transport errors.
