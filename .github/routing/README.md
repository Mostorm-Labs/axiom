# Local SDK release builds

Dispatch **Axiom SDK and demo release** on main with all defaults for a full verification without publication. The workflow SHA and positive parent run number identify all packages. Use a fresh run for every new compilation. For manual dispatch on a different ref, pass the full reviewed SHA as reviewed_sha. Standalone RN dispatch accepts main on main or the full selected SHA as tag. Standalone builds use Build 0.

| Machine | Work |
| --- | --- |
| mac-ci-arm64-02 (490) | Web and Chrome, Apple device and simulator, Android arm64 and x86_64, RN packaging, reviewed PR and release checks |
| mac-ci-arm64-03-Gin (666) | Main, SDK, RN and approved release execution, plus reviewed PR checks |
| windows-ci-02 (463) | Windows SDK, Demo, 33 service tests, Session 1 test and both external consumers |
| windows-ci-01 (464) | Noninteractive Windows x64 native build and RN Windows package |

Keep the ordinary desktop user logged into Session 1 on 02. Each verification uses a unique passwordless limited task with no triggers. Its scheduler limit is 22 minutes. The controller waits at most 23 minutes and removes the task and handoff. Inspect the identified directory and task after an interrupted machine shutdown.

## Replaying PR selection

Run `python3 tools/ci/classify.py BASE_SHA HEAD_SHA CHANGED_FILE_COUNT` with both commits available. For #228, `python3 tools/ci/classify.py eda4978b4^1 eda4978b4^2 2` selects only `ci`. The PR workflow still runs `classify` and `pr-gate`. The simulator flag only matters when Apple is selected.

The classifier compares both versions of known workflows to isolate pre-checkout checks and main routing jobs. Changes outside those blocks keep the owning workflow checks. Release changes run contract and packaging tests on hosted Linux. The trusted Apple controller uses paths alone and never reads PR workflow bodies. Mixed changes combine their scopes, including both sides of renames. Missing or inconsistent diffs select all lanes. Main push regression runs independently.

## Scope and trust

All Linux checks, including reusable, manual and release workflows, use GitHub-hosted Ubuntu runners.

Only luckievan can request local release builds in a public repository. A private repository may set AXIOM_LOCAL_ACTOR to designate its operator instead. Review the selected SHA before dispatching. Release tags must point to current main and match the logical version. Only tag push or explicit publication on that tag can publish the complete SDK. Web preview publication remains a separate explicit main dispatch. Keep organization runner and workflow write access restricted. An author able to edit the workflow can also edit its conditions.

Public-repository PRs default to hosted machines. Only the [reviewed Apple path](../../docs/pr-apple-queue.md) can opt in to the existing Default Mac registrations for a specific audited pair. PR checks use ci-sdk.yml and ci-native.yml independently of the release workflow. PRs never use 464 or release handoff. On the first main push by luckievan, two read-only sibling workflows handle Web, iOS and the Apple adapter on either eligible Mac and desktop SDK tests on Windows 463. Hosted controllers wait up to 300 seconds for Mac or 180 seconds for Windows for assignment and allow 90 more seconds to confirm cancellation. Only a missing run or confirmed unassigned cancellation selects hosted checks. An assigned failure, ambiguous run or uncertain cancellation blocks the gate. Other actors and manual main regressions use hosted jobs. Repeated PR and main checks use Build 0.

The main Mac pool uses Default with self-hosted, macOS and ARM64. Before checkout it uses Actions read access to check the assignment for its own run attempt. Both the job and the hosted controller require group 1 and the exact registered pair (490, mac-ci-arm64-02) or (666, mac-ci-arm64-03-Gin). A wrong assignment fails the gate. Main and release checks use separate assignment proofs. Neither proof authorizes a PR job. Persistent locked-asset caching stays on 490.

Main Mac regression selects Python once before staging inputs. It checks `/Library/Frameworks/Python.framework/Versions/3.12/bin/python3` first and uses `/opt/homebrew/opt/python@3.12/bin/python3.12` only when the first path is missing. The runner account needs native arm64 CPython 3.12 with ssl, venv, ensurepip and zlib, and a readable `/etc/ssl/cert.pem`. A failed probe or build stops the job. Both staging steps and both temporary virtual environments use the same resolved executable. Cleanup remains independent of that selection.

Identity and the exact-main regression proof run on hosted Ubuntu. Separate Ubuntu controllers dispatch one read-only child per portable validation using the reviewed ref, commit, parent run and Build. G0 and G1 are portable on formal and verification runs. Protocol consumer checks on ordinary verification and Web preview validation, Web preview validation itself and standalone Build 0 RN Windows and Apple/Android checks are portable too. Each uses the same locked tools, packages, checks and release cadence on either lane.

The controller uses the child job creation time, including time before the first poll. After 300 seconds queued it requests cancellation of that isolated child run only. Only confirmed unassigned cancellation permits one matching hosted run. A runner assignment, in-progress status or recorded steps latch the local execution. Failed checks, unexpected identities, missing or ambiguous children and cancellation uncertainty block the gate. Controller logs include the job URL, elapsed seconds, host and active step. Assigned jobs retain execution timeouts. Dispatch RN with the exact SHA as tag and probe enabled for a nonpublishing G0 queue drill on normal and deliberately unmatchable labels.

## Mac selection and rollout

Use administrator-controlled Actions variables. No controller polls the
organization runner inventory. GitHub distributes a single local request
among matching free registrations. Before rollout verify the two ARM64 Macs
are the only eligible members in Default, including offline workers. Add
`axiom-delivery-490` only to 02 and `axiom-check-666` only to 03. A missing
pin can strand later jobs. Test both labels before enabling a full build.
Windows signing and Session 1 stay on their existing groups.

| Variable | Purpose | Default |
| --- | --- | --- |
| AXIOM_MAC_POLICY | Main, SDK and RN verification | local-first |
| AXIOM_PR_MAC_POLICY | Reviewed PR override | inherits AXIOM_MAC_POLICY |
| AXIOM_RELEASE_MAC_POLICY | Formal tag, npm, protocol and preview publication | 02 |
| AXIOM_RELEASE_MAC_TARGETS | Comma-separated approved targets, e.g. `02,03,hosted` | empty, publication blocked |

Choose `02`, `03`, `hosted`, `auto` or `local-first`. Auto sends a share
directly to hosted (leading SHA nibble 0–3 for main and reviewed PRs, run ID
modulo eligible target count for SDK). The local pool has no machine order.
Local-first uses hosted only after 300 seconds queued and confirmed
unassigned cancellation if hosted is approved. Explicit release choices
never fail over. A read-only owner probe freezes one local identity or
hosted lane before a full build. A later busy owner waits. Failures after
assignment never select a second publisher. The hosted lane uses fresh
macOS 15 ARM64 instances. Only its ordered jobs can advance the run.
Never rerun a publication attempt. Inspect existing tags, drafts, receipts
and registry state before a separately approved fresh release.

1. Restrict Default to trusted workflows. Provision Python 3.12, Node,
   Xcode, NDK dependencies and Chrome on eligible Macs. Verify the private
   LAN path from both Windows workers to each approved local receiver.
   Confirm Apple ad-hoc framework signing and strict verification, without
   importing a private key. This workflow does not provide Developer ID signing.
2. Protect main and release tags, restrict workflow editing and environment
   administration. Configure `axiom-release` with required independent
   reviewers, protected source restrictions and no bypass. Set environment
   secrets `AXIOM_RELEASE_APPROVAL`, `AXIOM_NPM_TOKEN`, `WECOM_ROBOTS_KEY`
   and a read-only `AXIOM_STORE_TOKEN`. Use HTTPS npm.nearhub.cc with
   verified TLS and authenticated access from every approved lane. Restrict
   `axiom-transfer` to trusted revisions and provide a separate transfer
   token for create-only writes and reads. Keep `axiom-validation` free of
   publishing credentials. Do not expose environment credentials to PRs.
3. Configure `AXIOM_STORE_URL` as a private HTTPS object prefix accepting
   bearer-authenticated PUT with If-None-Match: * and GET without redirects.
   Keys are RUN/REVISION/{delivery,preview,protocol}/FILENAME. Require server
   enforcement of immutability, narrow token scope, encryption, audit and
   automatic expiry after the approved retry window. Hosted full builds
   exchange only receipt-listed files. Protocol and preview candidates use
   this store across runners. Recheck source revision, run and SHA256 on
   restore. Never upload keys or workspace trees. Missing storage blocks
   these paths. No public Actions artifacts are used.
4. Start with nonpublishing checks, then full dry runs on each target.
   Verify one probe, pinned owner, Windows receipts, all packages, strict
   signature verification, cleanup and network access. Add only qualified
   targets to the release list. Test the hosted path before enabling auto.
   Roll back by disabling PR enrollment and selecting a verified release
   target, or clear the release allowlist to block new publication.
   Keep in-flight work on the original revision and owner.

### Local delivery

Each producing machine keeps checked files under a unique delivery directory beside the runner temporary directory, outside checkout cleanup. The jobs exchange only run-bound receipts, public certificates and checksums through GitHub job outputs. The temporary HTTPS receiver on the selected Mac listens only on private addresses for up to ten minutes. Both Windows clients must reach the same Mac via the LAN. No firewall changes or persistent services are required. Certificates are pinned for each side. Only three fixed Windows outputs can be sent. A missing file, different digest or mismatched identity fails verification.

The Mac checks all nine ZIPs, five RN tarballs and the tested MCP tarball and generates the shared release record and checksums. A dry run removes the temporary delivery directories on all three machines. For publication, only the Mac retains the verified files by run ID to support publication-only retries. Each publication job checks its copy against the successful verification output. Remove the specific retained directory when publication and its retry window are complete. Interrupted runs may need per-run cleanup. GitHub Release creation, npm and notifications remain separate from read-only builds.

## PR evidence and scope

The PR gate accepts an edited title or body on main and integration/axiom-w10-w24
only after checking the original hosted run, the linked PR and live merge SHA,
actor, repository, base, head, file count, attempt and all job pages. A
forwarded gate cannot serve as the original. Incomplete, failed or superseded
evidence cannot authorize a merge. Changing the base requires fresh verification.
Draft events check the diff and classifier and deliberately leave a failing
formal gate. Marking ready starts verification even without another commit.
Windows P1 also listens for ready events on its native and transport paths.

Web and Windows have separate SDK calls. MCP consumes the same-run Web receipt
as soon as Web succeeds. The final gate checks both calls when selected.
Unreviewed Apple jobs can go directly to hosted runners. Reviewed requests
still require a decision and independent role results. A missing decision
never permits local execution.

The version shortcut accepts the synchronized SDK and MCP patch update pattern
only when every touched blob matches the expected substitutions. Its job checks
the merged dependency lock, RN dependencies, generated SDK files and package
identity. A partial change, mode change, extra path or different edit uses
normal selection. This shortcut does not change release qualification.

CLI changes run CTest with the macOS Native SDK and the portable Windows
profile. Headless ownership changes run the real Native multiboard test.
The Windows P1 host build is distinct from the Windows DLL package tests.
Skia test-only changes run the test suite. Each PR consumer smoke exports
a freshly verified archive in its own job and reopens that same file for both
build probes. Changes to the Skia lock include macOS desktop targets. Mixed
producer and lock changes require both results.
