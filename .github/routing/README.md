# SDK build placement

The SDK and RN release workflows own the build identity, concurrency, checks, artifacts and publication. Only their hosted selector can dispatch or cancel a local candidate. A candidate can read the repository and Actions metadata. It cannot publish. Keep runner groups restricted to trusted workflows and refs at the organization level. Workflow conditions alone cannot constrain arbitrary new workflows.

| Build | Preferred worker | Fallback |
| --- | --- | --- |
| Windows SDK, desktop gate and demo | windows-ci-02 (463), nearcast-tx-release-service | windows-2025 |
| Windows native RN runtime | windows-ci-01 (464), windows-build-signing | windows-2025 |
| macOS ARM64 native RN runtime | mac-ci-arm64-02 (490), Default | macos-15 |

Alternate release revisions, release Web builds, iOS, Android, package aggregation and publication stay hosted. The selector permits first attempts on main via workflow dispatch or release tags pointing to the current main commit. While a ref has no protection, the controlling actor must match AXIOM_LOCAL_ACTOR (default luckievan). Set this repository variable to a trusted release operator when ownership changes. Ordinary RN dispatch must resolve to exactly the workflow SHA. A tag pointing elsewhere stays hosted.

## Trusted PR checks

The credential-free, no-checkout Linux probe verified `linux-amd64-ci-01` with Docker but without system Ninja. Trusted same-repository PR Linux jobs, and read-only main dispatch or push jobs where an exact trusted revision is selected, use that exact label; forks and other actors remain hosted. Jobs validate the runner before checkout, put HOME, temporary data and pip user installs under the runner temporary directory, and use a SHA-256-pinned prebuilt Python 3.12 and isolated Ninja; they do not install system packages on the worker. Jobs share one runner and execute serially; none of these Linux jobs waits for another job on that same runner. Required OS, browser and cross-toolchain dependencies still need to be available or installed in the job, and offline or unavailable runners remain queued without a hosted fallback. SDK release-tag identity and protocol verification also use Linux only after checking the tag SHA against current main before checkout. Publishing, notifications, other release-tag jobs and the write-permission dispatch selector remain hosted: the shared persistent worker cannot safely hold their write tokens or publication credentials without a separate protected execution environment.

On private, same-repository PRs into main, only a matching trusted operator as author, event actor and triggering actor may run direct local checks. AXIOM_LOCAL_ACTOR defaults to luckievan. The operator must review every proposed commit before triggering an update. Forks and other actors retain hosted jobs. Keep workflow and repository write access tightly controlled.

These jobs verify the GitHub PR merge SHA with read-only permissions. linux-amd64-ci-01 runs SDK identity and Linux checks; mac-ci-arm64-02 runs boundary, Web/WASM checks and the trusted PR infrastructure and producer-discovery matrix with an isolated Python environment. windows-ci-02 runs the SDK suite, limited desktop worker and those two matrix checks with the existing isolated Windows tools. No PR jobs use the signing runner or control other workflows. Unlike release selection, a direct PR job waits in the GitHub queue if its machine is unavailable. The main push boundary check uses the same Mac for the trusted operator.

The Semantic SDK consumer matrix also uses windows-ci-02 for Windows x64 and mac-ci-arm64-02 for macOS arm64 and the two iOS arm64 cross builds. The Mac jobs require the selected Xcode to provide both iPhoneOS and iPhoneSimulator SDKs. The Windows job requires 7-Zip to extract the checksum-verified locked LLVM installer into the job workspace without running its system installer; it checks the extracted clang-cl version before building. macOS x64 remains on `macos-15-intel`: an ARM64 host is not a native x64 validation worker. These jobs still upload their original evidence and require sufficient GitHub Actions artifact storage.

Local PRs build and exercise both ZIPs, validate their revision and version, and record SHA256 digests in the job summary. The temporary packages are removed without uploading to Actions storage. Release workflows still require artifact quota for grants, evidence and packages.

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
