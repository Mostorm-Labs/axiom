# Local SDK release builds

Dispatch **Axiom SDK and demo release** on main with all defaults for a full verification without publication. The workflow SHA and positive parent run number identify all packages. Use a fresh run for every new compilation. For manual dispatch on a different ref, pass the full reviewed SHA as reviewed_sha. Standalone RN dispatch accepts main on main or the full selected SHA as tag. Standalone builds use Build 0.

| Machine | Work |
| --- | --- |
| mac-ci-arm64-02 (490) | Web and Chrome, Apple device and simulator, Android arm64 and x86_64, RN packaging and release checks |
| mac-ci-arm64-03-Gin (666) | Trusted main regression only. Web, Chrome, iOS device and simulator builds and Apple reference checks |
| windows-ci-02 (463) | Windows SDK, Demo, 33 service tests, Session 1 test and both external consumers |
| windows-ci-01 (464) | Noninteractive Windows x64 native build and RN Windows package |

Keep the ordinary desktop user logged into Session 1 on 02. Each verification uses a unique passwordless limited task with no triggers. Its scheduler limit is 22 minutes. The controller waits at most 23 minutes and removes the task and handoff. Inspect the identified directory and task after an interrupted machine shutdown.

## Scope and trust

All Linux checks, including reusable, manual and release workflows, use GitHub-hosted Ubuntu runners.

Only luckievan can request local release builds in a public repository. A private repository may set AXIOM_LOCAL_ACTOR to designate its operator instead. Review the selected SHA before dispatching. Release tags must point to current main and match the logical version. Only tag push or explicit publication on that tag can publish the complete SDK. Web preview publication remains a separate explicit main dispatch. Keep organization runner and workflow write access restricted. An author able to edit the workflow can also edit its conditions.

All public-repository PRs stay on hosted machines. PR checks use ci-sdk.yml and ci-native.yml independently of the release workflow. PRs never use 464 or release handoff. On the first main push by luckievan, two read-only sibling workflows handle Web, iOS and the Apple adapter on Mac 490 or 666 and desktop SDK tests on Windows 463. Hosted controllers wait up to 180 seconds for assignment and allow 90 more seconds to confirm cancellation. Only a missing run or confirmed unassigned cancellation selects hosted checks. An assigned failure, ambiguous run or uncertain cancellation blocks the gate. Other actors and manual main regressions use hosted jobs. Repeated PR and main checks use Build 0.

The main Mac job requests the Default group and all three labels (self-hosted, macOS, ARM64). Before checkout it uses Actions read access to check the assignment for its own run attempt. Both the job and the hosted controller require group 1 and the exact registered pair (490, mac-ci-arm64-02) or (666, mac-ci-arm64-03-Gin). A wrong assignment fails the gate. The shared checkout and tool scripts accept 666 only in the verified Build 0 main job. Release, RN, signing, delivery and persistent locked-asset caching remain restricted to their existing machines.

Identity and the exact-main regression proof run on hosted Ubuntu. Separate Ubuntu controllers dispatch one read-only child per portable validation using the reviewed ref, commit, parent run and Build. G0 and G1 are portable on formal and verification runs. Protocol consumer checks on ordinary verification and Web preview validation, Web preview validation itself and standalone Build 0 RN Windows and Apple/Android checks are portable too. Each uses the same locked tools, packages, checks and release cadence on either lane.

The controller uses the child job creation time, including time before the first poll. After 300 seconds queued it requests cancellation of that isolated child run only. Only confirmed unassigned cancellation permits one matching hosted run. A runner assignment, in-progress status or recorded steps latch the local execution. Failed checks, unexpected identities, missing or ambiguous children and cancellation uncertainty block the gate. Controller logs include the job URL, elapsed seconds, host and active step. Assigned jobs retain execution timeouts. Dispatch RN with the exact SHA as tag and probe enabled for a nonpublishing G0 queue drill on normal and deliberately unmatchable labels.

Physical Session 1, the local Chrome diagnostic, retained protocol candidates (including explicit protocol validation), Web preview publication, all producers feeding LAN delivery even on dry runs, signing, collection, cleanup and publication still wait for trusted hardware. No validation job transfers products, encrypted or otherwise. Hosted success never supplies a local receipt. Publication still requires a successful main push for the exact revision and the RELEASE decision requires physical evidence. A verification-only dispatch checks NIGHTLY logic. Protocol candidates for publication and explicit validation are retained in the Mac runner work root under axiom-protocol-RUN_ID. A publication retry must match the original check annotation and source identity. Remove retained candidates after the retry window. MCP uses the local Web build and publishes only after Web npm succeeds. GitHub Actions orchestration, private checkout, existing locked SDK releases, tool downloads and the configured registries still require connectivity.

## Delivery

Each producing machine keeps checked files under a unique delivery directory beside the runner temporary directory, outside checkout cleanup. The jobs exchange only run-bound receipts, public certificates and checksums through GitHub job outputs. The temporary HTTPS receiver on 490 listens only on private addresses for up to ten minutes. Both Windows clients must reach the same Mac via the LAN. No firewall changes or persistent services are required. Certificates are pinned for each side. Only three fixed Windows outputs can be sent. A missing file, different digest or mismatched identity fails verification.

The Mac checks all nine ZIPs, five RN tarballs and the tested MCP tarball and generates the shared release record and checksums. A dry run removes the temporary delivery directories on all three machines. For publication, only the Mac retains the verified files by run ID to support publication-only retries. Each publication job checks its copy against the successful verification output. Remove the specific retained directory when publication and its retry window are complete. Interrupted runs may need per-run cleanup. GitHub Release creation, npm and notifications remain separate from read-only builds.
