# SDK build placement

The SDK and RN release workflows own the build identity, concurrency, checks, artifacts and publication. Only their hosted selector can dispatch or cancel a local candidate. A candidate can read the repository and Actions metadata. It cannot publish. Keep runner groups restricted to trusted workflows and refs at the organization level. Workflow conditions alone cannot constrain arbitrary new workflows.

| Build | Preferred worker | Fallback |
| --- | --- | --- |
| Windows SDK, desktop gate and demo | windows-ci-02 (463), nearcast-tx-release-service | windows-2025 |
| Windows native RN runtime | windows-ci-01 (464), windows-build-signing | windows-2025 |
| macOS ARM64 native RN runtime | mac-ci-arm64-02 (490), Default | macos-15 |

Alternate release revisions, release Web builds, iOS, Android, package aggregation and publication stay hosted. The selector permits first attempts on main via workflow dispatch or release tags pointing to the current main commit. While a ref has no protection, the controlling actor must match AXIOM_LOCAL_ACTOR (default luckievan). Set this repository variable to a trusted release operator when ownership changes. Ordinary RN dispatch must resolve to exactly the workflow SHA. A tag pointing elsewhere stays hosted.

## Trusted PR checks

Linux CI, including release and manual validation, uses GitHub-hosted Ubuntu. The repository is public: direct local PR routing for Windows and macOS retains its private-repository guard and therefore does not select those workers for public PRs. Fork and untrusted PR code must never be given self-hosted machine access; organization runner-group policy is the enforcement boundary because a PR can change its own workflow conditions.

For the reviewed `operation-parsing` branch only, an operator can explicitly dispatch the SDK workflow with `mac_probe_only=true` and `mac_probe_revision` set to that branch's exact SHA. The probe has no checkout, Actions permissions, publish credentials or PR trigger and checks the named ARM64 worker and its macOS/iOS SDKs. Probe mode disables build, release, publish and notification paths, even if conflicting inputs are supplied. A queued job is not proof that the runner is available; cancel a probe that remains queued after the operator's bounded observation. The probe does not authorize running PR code on a persistent worker.

The existing private-repository Windows and macOS routing remains available under its original trusted-operator conditions. The Semantic SDK consumer matrix preserves native macOS x64 on `macos-15-intel`; the ARM64 machine is never used as a substitute. Release selection, publish gates and credential handling retain their existing rules.

## Failure rules for release selection

1. Check the main revision before loading the selector. A failed read selects hosted. Dispatch one candidate per eligible target. No organization token is required.
2. For up to 120 seconds watch the specific run for the expected job, group, runner ID, name, SHA, attempt and completed host preflight. Only a job waiting for a matching grant can be selected. A candidate waiting in queue, inaccessible, offline, busy for the entire window, or missing its desktop receives no grant. Request cancellation of that candidate and route to hosted. REST requests have separate short timeouts. Hosted capacity and billing must be available.
3. A one-day parent artifact binds the grant to the candidate, target and build. The candidate checks the live parent and exact grant before checkout. A late start cannot build without this grant. Once granted, failures, skipped checks, cancellations, identity changes, lost workers and missing artifacts fail the parent. Start a fresh run to recompile.
4. A hosted collector verifies the accepted job and downloads only its named payload and evidence. It preserves the original artifact names. Publishing stays in the existing release jobs. Never start the candidate directly for a release.

## Desktop gate

Keep an ordinary user signed in to Session 1 on 02. A unique demand-only scheduled task runs with the interactive token and limited privileges. There is no stored password or persistent agent. The service builds both ZIPs and the desktop reads them, returning only evidence and a receipt. The scheduler enforces 22 minutes. The controller stops waiting after 23 minutes and removes the task in a finally block. A second cleanup step verifies task and handoff removal. A machine crash may interrupt cleanup. Inspect only the task and directory identified by the affected run before any manual recovery.

## Non-publishing verification

On main dispatch “Axiom SDK and demo release” with all defaults. Verify the selector links to 463, all 33 service tests and one desktop test pass, FC08 and both consumers pass, the temporary task disappears, and the Web job stays hosted. A standalone RN dispatch with the same main SHA and build zero exercises 464 and 490. Use the mocked queue scenarios below instead of stopping shared workers.

```sh
python3 -m unittest discover -s .github/desktop
python3 -m unittest discover -s tools/release/tests
python3 -m unittest verification.tests.test_ci_trigger_boundaries
```
