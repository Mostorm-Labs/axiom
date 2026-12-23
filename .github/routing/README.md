# Local SDK release builds

Dispatch **Axiom SDK and demo release** on main with all defaults for a full verification without publication. The workflow SHA and positive parent run number identify all packages. Use a fresh run for every new compilation. For manual dispatch on a different ref, pass the full reviewed SHA as reviewed_sha. Standalone RN dispatch accepts main on main or the full selected SHA as tag. Standalone builds use Build 0.

| Machine | Work |
| --- | --- |
| mac-ci-arm64-02 (490) | Identity, Web and Chrome, Apple device and simulator, Android arm64 and x86_64, RN packaging and release checks |
| windows-ci-02 (463) | Windows SDK, Demo, 33 service tests, Session 1 test and both external consumers |
| windows-ci-01 (464) | Noninteractive Windows x64 native build and RN Windows package |

Keep the ordinary desktop user logged into Session 1 on 02. Each verification uses a unique passwordless limited task with no triggers. Its scheduler limit is 22 minutes. The controller waits at most 23 minutes and removes the task and handoff. Inspect the identified directory and task after an interrupted machine shutdown.

## Scope and trust

All Linux checks, including reusable, manual and release workflows, use GitHub-hosted Ubuntu runners.

Only luckievan can request local release builds in a public repository. A private repository may set AXIOM_LOCAL_ACTOR to designate its operator instead. Review the selected SHA before dispatching. Release tags must point to current main and match the logical version. Only tag push or explicit publication on that tag can publish the complete SDK. Web preview publication remains a separate explicit main dispatch. Keep organization runner and workflow write access restricted. An author able to edit the workflow can also edit its conditions.

Public-repository PRs default to hosted machines. Only the [reviewed Apple path](../../docs/pr-apple-queue.md) can opt in to local PR checks. PR checks use ci-sdk.yml and ci-native.yml independently of the release workflow. PRs never use 464 or release handoff. On the first main push by luckievan, two read-only sibling workflows handle Web, iOS and the Apple adapter on Mac 490 and desktop SDK tests on Windows 463. Hosted controllers wait up to 180 seconds for assignment and allow 90 more seconds to confirm cancellation. Only a missing run or confirmed unassigned cancellation selects hosted checks. An assigned failure, ambiguous run or uncertain cancellation blocks the gate. Other actors and manual main regressions use hosted jobs. Repeated PR and main checks use Build 0.

Release validation stays local, including G0 logical profiles, G1 and the protocol consumer. Publication still requires a successful main push for the exact revision and the RELEASE decision requires physical evidence. A verification-only dispatch checks NIGHTLY logic. Protocol candidates for publication and explicit validation are retained in the Mac runner work root under axiom-protocol-RUN_ID. A publication retry must match the original check annotation and source identity. Remove retained candidates after the retry window. Release builds queue without hosted fallback. MCP uses the local Web build and publishes only after Web npm succeeds. GitHub Actions orchestration, private checkout, existing locked SDK releases, tool downloads and the configured registries still require connectivity.

## Delivery

Each producing machine keeps checked files under a unique delivery directory beside the runner temporary directory, outside checkout cleanup. The jobs exchange only run-bound receipts, public certificates and checksums through GitHub job outputs. The temporary HTTPS receiver on 490 listens only on private addresses for up to ten minutes. Both Windows clients must reach the same Mac via the LAN. No firewall changes or persistent services are required. Certificates are pinned for each side. Only three fixed Windows outputs can be sent. A missing file, different digest or mismatched identity fails verification.

The Mac checks all nine ZIPs, five RN tarballs and the tested MCP tarball and generates the shared release record and checksums. A dry run removes the temporary delivery directories on all three machines. For publication, only the Mac retains the verified files by run ID to support publication-only retries. Each publication job checks its copy against the successful verification output. Remove the specific retained directory when publication and its retry window are complete. Interrupted runs may need per-run cleanup. GitHub Release creation, npm and notifications remain separate from read-only builds.
