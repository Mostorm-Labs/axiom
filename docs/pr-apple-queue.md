# Reviewed PR Apple validation

The default is GitHub-hosted macos-15. Forks, other authors, other operators and unreviewed revisions stay there. No PR job has Actions write access. The classifier selects iOS ARM64, its optional ARM64 simulator, GT-G0-13,
native macOS and the Darwin shell checks independently. A single explicitly reviewed lane can still use its
existing route. Reviewed combinations with a complete supported role set share one
sandboxed worker and a digest-bound evidence packet. Reviewed Headless bundles require the ARM64 SDK and every selected installed
suite, including the browser. Real Chrome capture and reopen run in trusted hosted Linux (`ubuntu-24.04`) jobs with full Chrome sandboxing, while the local Mac worker runs all native Headless suites and the native handoff phase inside `pr-sandbox.sh` without Chrome or `launchservicesd`. The worker joins the parent Linux Web receipt and Chrome capture artifact through its live Ubuntu proxy, binds its native evidence and return checkpoint to the child run and the same merge tree, and `pr-gate` requires the matched Linux Chrome reopen proof. Unsupported selections stay hosted. Metadata edits can reuse an equivalent completed PR gate.

## Hosted path for isolated selections

The two mutually exclusive callers in `pr-gate.yml` use the same single
`macos-15` job in `pr-mac.yml` with a six-hour ceiling. Only the headless
caller waits for the Web producer. The remaining Mac lanes can start after
classification, even when another PR job independently needs Web. A PR with
none of these lanes requests no Mac for them.

* The Darwin step checks shell syntax and assignment behavior.
* Native macOS and headless share one ARM64 build. The job uploads the
  original Build 0 evidence and verifies its file hashes. Only the disposable
  consumer copy receives an ad hoc signature and strict verification.
* iOS device and selected simulator builds have separate install directories
  and evidence uploads. GT-G0-13 runs in a detached worktree at the same merge
  and uploads its iPhone and iPadOS logical reference evidence separately.
* Headless validates the same-run Web archive, receipt and package lock for
  its isolated installation. It runs the full suite and checks the TAP counts.
  The standalone MCP consumer retains its own installation and tests.

The Ubuntu role summaries report individual step results. The single
`pr-gate` also requires a successful selected job, the exact step set,
unique upload IDs and matching merge, run, attempt and Web receipt.
Successful dependencies can be reused from an earlier attempt of the same
run. Missing evidence, cancellation and test failures block the gate.
Only a confirmed capacity cancellation before any runner allocation or
step execution can qualify the combined job for hosted recovery.
The formal regression keeps its own iOS workflow.

## Activation and trust

1. Leave the pool and review unset during deployment. Audit the current main
   SHA including controller, guard and Actions dependencies. The exact approval
   pins that SHA. Branch protection is not consulted. Trust in main writers,
   variable editors and existing runner accounts is essential. A malicious main
   writer can replace these checks. Restrict who can write code and variables.
2. Verify Default group 1 only matches mac-ci-arm64-02 (490) and
   mac-ci-arm64-03-Gin (666) for self-hosted, macOS, ARM64. Confirm organization
   policy prevents arbitrary workflow copies and PR branches from directly
   scheduling on these hosts. Allow the trusted
   Mostorm-Labs/axiom/.github/workflows/pr-apple-local.yml@refs/heads/main
   alongside existing trusted workflows. If this cannot be enforced, keep
   hosted execution. The guard cannot constrain a different workflow.
3. Verify both machines have sandbox-exec, an approved Xcode installation,
   native CPython 3.12 and HTTPS access for locked
   SDKs, wheels and Node 24.18.0. Verify denied access to signing services,
   host state and private destinations with host controls. Check cleanup after
   cancellation and crashes before reuse. Do not leave release keys accessible.
4. Set repository Actions variable AXIOM_PR_MAC_POLICY to local-first.
   GitHub assigns either free matching runner. Optional 02 and 03 require
   the unique labels axiom-delivery-490 and mac-ci-arm64-03 respectively.
   Choose hosted for direct hosted execution or auto to distribute a share
   directly to hosted. Set AXIOM_APPLE_POOL to reviewed-existing-v1 after
   qualification. No new runner registrations or ID variables are used.

After reviewing all code, scripts and dependencies, a trusted administrator records the two full lowercase commit IDs as repository Actions variable AXIOM_APPLE_REVIEW in the form BASE_SHA:HEAD_SHA. This is a public approval, never a secret. Open the reviewed same-repository PR as luckievan or generate a fresh PR event as that operator. Do not rerun a reviewed attempt. Clear the approval after completion. Changes to either revision invalidate approval. The controller validates the PR path, author, triggering actor, repository, base, head, current synthetic merge and both ordered parents. The worker checks them again before fetching reviewed code. Only trusted main code receives a controller token. No PR artifacts or caches are loaded by the controller.

Each reviewed role has a separate Ubuntu controller and read-only child run. The 300 seconds begin at local job creation. Assignment or execution evidence permanently prevents fallback. After a confirmed unassigned cancellation the read-only PR observer calls the existing hosted workflow for the same merge. Any ambiguity, timeout, real failure or missing result blocks the required check. Initial GET visibility failures retry at most six times. Dispatch and cancellation are never retried. Only one route may succeed. Individual roles check evidence on disk. Bundles upload only the one-day evidence packet. Neither path delivers an SDK. Existing hosted evidence rules remain unchanged.

## Validation

Run Python unittest discovery under tools/ci and Node tests in .github/routing. For a trusted drill record the parent run, merge, controller job, child creation, assignment or cancellation, runner ID, execution time and pr-gate outcome. Verify an idle Mac accepts work and a naturally busy pool leaves another role queued for at least 300 seconds. Do not occupy or interrupt the machine. For a negative drill use a reviewed failing assertion and confirm no hosted substitute runs. A successful hosted-only PR does not establish a local hit or timed handoff.


## Hosted recovery and rollout checks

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

The trusted wrapper passes an explicit environment without tokens or runner
command files, a temporary home and a fresh virtual environment. The macOS
sandbox limits data reads, writes and keychain IPC. It cannot provide a
separate kernel, guarantee clean host state, or prevent all outbound network
or IPC access. Only approve code trusted at the level of a maintainer.
Keep egress restrictions and crash cleanup outside the PR process. Review
the exact tree again after any change, including changes to main. GitHub
variables are captured when runs are queued. Clearing approval does not
revoke an already running job. Drain before reusing the hosts for release.
Roll back by clearing AXIOM_APPLE_REVIEW and AXIOM_APPLE_POOL and selecting
hosted. Leave the main and release policies unchanged.

For hosted recovery alone, take only `.github/workflows/pr-capacity.yml` and
`.github/routing/pr-capacity.test.cjs` on the original base. The original
`mac_host` and the reviewed workflow's `mac_host / darwin` are both recognized.
A duplicate recovery notification checks the controller title and run ID
before writing. Missing, truncated or inconsistent API results block recovery.
The check assumes visible run history and cannot make GitHub's reads and POST
atomic. No dispatch, cancellation or rerun POST is retried on transport errors.
