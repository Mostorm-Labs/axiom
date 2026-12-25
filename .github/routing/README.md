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

The classifier compares both versions of known workflows to isolate pre-checkout checks and main routing jobs. Changes outside those blocks keep the owning workflow checks. Release changes run contract and packaging tests on hosted Linux. The trusted Apple controller uses paths alone and never reads PR workflow bodies. Mixed changes combine their scopes, including both sides of renames. Missing or inconsistent diffs select all lanes. Ordinary main pushes run none of the three regression workflows.

## Scope and trust

All Linux checks, including reusable, manual and release workflows, use GitHub-hosted Ubuntu runners.

Only luckievan can request local release builds in a public repository. A private repository may set AXIOM_LOCAL_ACTOR to designate its operator instead. Review the selected SHA before dispatching. Release tags must point to current main and match the logical version. Only tag push or explicit publication on that tag can publish the complete SDK. Web preview publication remains a separate explicit main dispatch. Keep organization runner and workflow write access restricted. An author able to edit the workflow can also edit its conditions.

Public-repository PRs default to hosted machines. Only the [reviewed Apple path](../../docs/pr-apple-queue.md) can opt in to the existing Default Mac registrations for a specific audited pair. PR checks use ci-sdk.yml and ci-native.yml independently of the release workflow. PRs never use 464 or release handoff. Only after formal SDK source and identity checks, two read-only sibling workflows handle Web, iOS and the Apple adapter on either eligible Mac and desktop SDK tests on Windows 463. Hosted controllers wait up to 300 seconds for Mac or 180 seconds for Windows for assignment and allow 90 more seconds to confirm cancellation. After local dispatch only confirmed unassigned cancellation selects hosted checks. A missing dispatch receipt blocks release. An assigned failure, ambiguous run or uncertain cancellation blocks the gate. Regression checks use Build 0 independently of the release build number.

The main Mac pool uses Default with self-hosted, macOS and ARM64. Before checkout it uses Actions read access to check the assignment for its own run attempt. Both the job and the hosted controller require group 1 and the exact registered pair (490, mac-ci-arm64-02) or (666, mac-ci-arm64-03-Gin). A wrong assignment fails the gate. Main and release checks use separate assignment proofs. Neither proof authorizes a PR job. Persistent locked-asset caching stays on 490.

Main Mac regression selects Python once before staging inputs. It checks `/Library/Frameworks/Python.framework/Versions/3.12/bin/python3` first and uses `/opt/homebrew/opt/python@3.12/bin/python3.12` only when the first path is missing. The runner account needs native arm64 CPython 3.12 with ssl, venv, ensurepip and zlib, and a readable `/etc/ssl/cert.pem`. A failed probe or build stops the job. Both staging steps and both temporary virtual environments use the same resolved executable. Cleanup remains independent of that selection.

Identity and the same-run SDK regression proof run on hosted Ubuntu. Separate Ubuntu controllers dispatch one read-only child per portable validation using the reviewed ref, commit, parent run and Build. G0 and G1 are portable on formal and verification runs. Protocol consumer checks on ordinary verification and Web preview validation, Web preview validation itself and standalone Build 0 RN Windows and Apple/Android checks are portable too. Each uses the same locked tools, packages, checks and release cadence on either lane.

The controller uses the child job creation time, including time before the first poll. After 300 seconds queued it requests cancellation of that isolated child run only. Only confirmed unassigned cancellation permits one matching hosted run. A runner assignment, in-progress status or recorded steps latch the local execution. Failed checks, unexpected identities, missing or ambiguous children and cancellation uncertainty block the gate. Controller logs include the job URL, elapsed seconds, host and active step. Assigned jobs retain execution timeouts. Dispatch RN with the exact SHA as tag and probe enabled for a nonpublishing G0 queue drill on normal and deliberately unmatchable labels.

## Mac selection and rollout

Use administrator-controlled Actions variables. No controller polls the
organization runner inventory. GitHub distributes a single local request
among matching free registrations. Before rollout verify the two ARM64 Macs
are the only eligible members in Default, including offline workers. Add
`axiom-delivery-490` only to 02 and `axiom-check-666` only to 03. A missing
pin can strand later jobs. Test both labels before enabling a full build.
Local delivery retains the two Windows groups. An explicitly hosted full
release also selects hosted regression, SDK and nested RN Windows jobs.
The hosted policy never falls back to a local worker.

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
macOS 15 ARM64 and Windows 2025 x64 instances. Only its ordered jobs can
advance the run.
Never rerun a publication attempt. Inspect existing tags, drafts, receipts
and registry state before another authorized release.

### Before creating a release tag

The designated operator runs `sdk-registry-check.yml` on protected main.
Restrict the `axiom-registry-read` environment to main and give it only
`AXIOM_NPM_READ_TOKEN`, an authenticated, read-only identity with visibility
of the full `@mostorm` scope. Keep publishing and storage access out of it.
Use the dedicated `https://npm.nearhub.cc/` endpoint. Verify that the publisher
can create new packages as well as publish existing packages. Read checks
cannot prove write privileges.

Leave `first_publish` empty for existing packages. Only after the registry
owner confirms absence and creation rights, supply the exact comma-separated
`@mostorm/name@version` coordinates for first publication of Protocol and/or
MCP. Derive versions from the SDK and MCP manifests. This declaration applies
to this SHA and is checked against authenticated metadata and exact version
lookups, including an existing Web version as a positive control. A generic
404, inconsistent visibility, an occupied version or failed authentication
blocks publication. Use the same operator to create the immutable tag once
the preflight has succeeded. The SDK run verifies that earlier result and
rechecks all coordinates with the publisher before creating the draft.

A formal candidate runs one full regression after identity checks and before
owner selection. Its proof binds the same tag, SHA, run and attempt. A push
to main does not produce this proof. Before the first write, the release
checks the sole Protocol candidate job (legacy or SDK-prefixed name), its
digest and the private bytes. A failure cannot be repaired by rerunning a job.

### Hosted qualification

Select `hosted` in both release variables only after qualifying the entire
route. Windows producers need registered MSVC 14.51 and the locked SDKs.
The SDK machine must also supply a distinct limited interactive Session 1
with hardware D3D12 and WebGL2. The service tests, desktop case and installed
and unpacked consumer receipts still run on the same machine. A standard
[hosted Windows runner](https://docs.github.com/en/actions/reference/runners/github-hosted-runners)
runs as administrator and does not establish that second session. A WARP
regression cannot satisfy this gate.

Require a qualified signing facility before packaging. In `axiom-transfer`
pin the approved leaf certificate DER SHA-256 as `AXIOM_WINDOWS_SIGNER_SHA256`.
The hosted producers verify embedded Authenticode signatures on the SDK,
Demo and RN Windows binaries before creating delivery receipts. No signing
key or signing service is provisioned by these workflows. Missing desktop
evidence, an unsigned build or a missing pin blocks delivery. Each hosted
producer removes its own temporary staging even on failure. Private objects
expire at the store. The publisher has read-only access.

### Environment and storage rollout

1. Restrict Default to trusted workflows. Provision Python 3.12, Node,
   Xcode, NDK dependencies and Chrome on eligible Macs. Verify the private
   LAN path from both Windows workers to each approved local receiver.
   Confirm Apple ad-hoc framework signing and strict verification, without
   importing a private key. This workflow does not provide Developer ID signing.
2. Protect main and release tags, restrict workflow editing and environment
   administration. Restrict `axiom-release` to protected release refs with
   no bypass. The authorized operator and the automatic checks below are
   required. There is no second reviewer or approval flag in the workflow.
   Set environment secrets `AXIOM_NPM_TOKEN`, `WECOM_ROBOTS_KEY`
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

## Version tags with a selected-workflow runner group

The public entry files keep their original trigger, path, run ID and run
number. Neither entry schedules a runner itself. Only new revisions containing
these entry files support this layout.

| Caller or trigger | Jobs that can request a local Mac |
| --- | --- |
| Formal SDK regression via bot dispatch | main-local-mac.yml on main (Windows group separately allows main-local-win.yml on main) |
| Reviewed Apple dispatch | pr-apple-local.yml on main, subject to the separate approval procedure |
| sdk-preview-release.yml tag push or manual selection | sdk-execute.yml on main for build, protocol, transfer, verification, cleanup, publication and notification |
| SDK react-native job | rn-execute.yml from the same control commit for native packaging |
| rn-sdk-release.yml independent dispatch or SDK queue child | rn-execute.yml on main for owner, native or validation |

The Axiom Mac subset of **Selected workflows** is below. Never replace the
shared Default list with this subset. Inventory other repositories, Linux,
existing Windows groups, low-frequency workflows and in-flight callers first.
Windows jobs now defined in the execution files also need those paths if their
own groups use workflow restrictions. Keep existing Windows selectors.

```text
Mostorm-Labs/axiom/.github/workflows/main-local-mac.yml@refs/heads/main
Mostorm-Labs/axiom/.github/workflows/pr-apple-local.yml@refs/heads/main
Mostorm-Labs/axiom/.github/workflows/sdk-execute.yml@refs/heads/main
Mostorm-Labs/axiom/.github/workflows/rn-execute.yml@refs/heads/main
```

GitHub checks the [direct job definition](https://docs.github.com/en/enterprise-cloud@latest/actions/how-tos/manage-runners/self-hosted-runners/manage-access).
Use explicit branch refs in group settings. In workflow calls use
`@main` and relative nested calls per the
[reuse syntax](https://docs.github.com/en/actions/how-tos/reuse-automations/reuse-workflows).
Reserve the tag name `main` so it cannot shadow the branch. Only trusted
administrators may change main, tags, workflow inputs or environment policy.
No wildcard or per-version group edit is required. Do not grant the group to
the tag wrappers, the hosted release-source guard or sdk-route controller.

The [job context](https://docs.github.com/en/actions/reference/workflows-and-actions/contexts#job-context)
identifies the control revision on GitHub.com. The guard checks the current
main SHA, the caller path and entry bytes, event, attempt, operator, repository
IDs and selected ref resolution. Child runs also require their parent before
scheduling and again on assignment. The policy and controller use their job
workflow SHA. Product checkouts use the original caller SHA. An existing
protocol-only retry keeps its independently verified source revision.
Release environments and scoped secrets belong to execution jobs. Calling
jobs declare the maximum permissions required below them, with no inherited
secrets. Individual jobs narrow them. These fields require GitHub.com support.

For manual checks choose the reviewed branch or tag in the original dispatch
UI and supply its complete commit in reviewed_sha (RN standalone uses tag).
A main-only default remains available. For formal publication the selected
version tag must still resolve to the approved main tip, match sdk/version.json
and pass protected-ref, latest regression, capability and environment gates.
No force update, rerun or substitution of main sources. A tag change blocks
subsequent delivery. Cleanup still uses the selected owner and original run.
API reads and publication cannot be atomic. Keep tag mutations locked during
delivery. Inspect existing drafts and package receipts after any interruption.

Before rollout verify 02 has axiom-delivery-490 and 03 has axiom-check-666.
The shared labels alone cannot return later jobs to 03. Until qualified,
select a qualified pinned owner or hosted lane. Keep the PR pool unchanged.
First deploy the workers on main. In an authorized nonpublishing drill verify
the actual job workflow refs and caller SHA, exact Jobs API names including
`rn / source / verify`, assignment, one cancellation-only fallback after
300 seconds and cleanup. Then review group changes with all affected owners.
Older tags retain old workflows and may be blocked. Never retag a published
version or rerun an old build. For rollback stop new dispatches, drain work,
restore the previously reviewed access policy before reverting the workflow
set together, and retain verified artifacts and receipts.
