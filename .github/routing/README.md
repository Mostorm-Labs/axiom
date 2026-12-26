# SDK verification and release builds

Dispatch **Axiom SDK and demo release** on main with all defaults for a full verification without publication. The workflow SHA and positive parent run number identify all packages. Use a fresh run for every new compilation. For manual dispatch on a different ref, pass the full reviewed SHA as reviewed_sha. Standalone RN dispatch accepts main on main or the full selected SHA as tag. Standalone builds use Build 0.

| Machine | Local verification roles |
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

Only luckievan can request local release builds in a public repository. A private repository may set AXIOM_LOCAL_ACTOR to designate its operator instead. Review the selected SHA before dispatching. Release tags must point to current main and match the logical version. For v2.10.5 only the protected tag push can publish the complete SDK. Web preview publication remains a separate explicit main dispatch. Keep organization runner and workflow write access restricted. An author able to edit the workflow can also edit its conditions.

Public-repository PRs default to hosted machines. Only the [reviewed Apple path](../../docs/pr-apple-queue.md) can opt in to the existing Default Mac registrations for a specific audited pair. PR checks use ci-sdk.yml and ci-native.yml independently of the release workflow. PRs never use 464 or release handoff. For a local-first verification, two read-only sibling workflows handle Web, iOS and the Apple adapter on either eligible Mac and desktop SDK tests on Windows 463. Hosted controllers wait up to 300 seconds for Mac or 180 seconds for Windows for assignment and allow 90 more seconds to confirm cancellation. After local dispatch only confirmed unassigned cancellation selects hosted checks. A missing dispatch receipt blocks release. An assigned failure, ambiguous run or uncertain cancellation blocks the gate. Regression checks use Build 0 independently of the release build number.

The main Mac pool uses Default with self-hosted, macOS and ARM64. Before checkout it uses Actions read access to check the assignment for its own run attempt. Both the job and the hosted controller require group 1 and the exact registered pair (490, mac-ci-arm64-02) or (666, mac-ci-arm64-03-Gin). A wrong assignment fails the gate. Main and release checks use separate assignment proofs. Neither proof authorizes a PR job. Persistent locked-asset caching stays on 490.

Main Mac regression selects Python once before staging inputs. It checks `/Library/Frameworks/Python.framework/Versions/3.12/bin/python3` first and uses `/opt/homebrew/opt/python@3.12/bin/python3.12` only when the first path is missing. The runner account needs native arm64 CPython 3.12 with ssl, venv, ensurepip and zlib, and a readable `/etc/ssl/cert.pem`. A failed probe or build stops the job. Both staging steps and both temporary virtual environments use the same resolved executable. Cleanup remains independent of that selection.

Identity and the same-run SDK regression proof run on hosted Ubuntu. For the protected tag push, the owner binds the approved hosted lane to the verified entry, tag, main tip, Build and regression proof. G0 and G1 validate those same inputs and run the RELEASE checks directly on GitHub-hosted macOS 15 ARM64 in that attempt. These jobs have read permissions only. No separate owner run or dispatch is needed.

The hosted Build 0 regression uses one macOS 15 job for iOS arm64, the arm64 simulator and the Apple adapter. It always requests the simulator. Each check must pass and upload separate evidence before the job returns the tag, commit, run and first attempt binding. The regression gate checks that binding and all three results. A cancelled or unassigned job blocks the release.

On manual runs, separate Ubuntu controllers dispatch one read-only child per portable validation using the reviewed ref, commit, parent run and Build. Protocol consumer checks on ordinary verification and Web preview validation, Web preview validation itself and standalone Build 0 RN Windows and Apple/Android checks are portable too. Each uses the same locked tools, packages, checks and release cadence on either lane.

The manual controller waits up to 120 seconds for incomplete job listings while the bound child is active. An incomplete listing cannot authorize success, cancellation or fallback. Duplicate candidates, wrong identities and terminal children without proof fail closed. The controller uses the child job creation time, including time before the first poll. After 300 seconds queued it requests cancellation of that isolated child run only. Only confirmed unassigned cancellation permits one matching hosted run. A runner assignment, in-progress status or recorded steps latch the local execution. Failed checks, unexpected identities, missing or ambiguous children and cancellation uncertainty block the gate. Controller logs include the job URL, elapsed seconds, host and active step. Assigned jobs retain execution timeouts. Dispatch RN with the exact SHA as tag and probe enabled for a nonpublishing G0 queue drill on normal and deliberately unmatchable labels.

## Mac selection and rollout

Use administrator-controlled Actions variables. No controller polls the
organization runner inventory. GitHub distributes a single local request
among matching free registrations. Before rollout verify the two ARM64 Macs
are the only eligible members in Default, including offline workers. Add
`axiom-delivery-490` only to 02 and `axiom-check-666` only to 03. A missing
pin can strand later jobs. Test both labels before enabling a full build.
A protected SDK tag push requires hosted regression and hosted Macs.
For v2.10.5 Windows SDK and RN producers use windows-2025. Only the interactive
hardware qualification runs on 463. There is no dispatch to 464.
A failure cannot fall back to a different machine.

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
never fail over. On manual runs a read-only owner probe freezes one local identity or
hosted lane before a full build. A later busy owner waits. Failures after
assignment never select a second publisher. The hosted lane uses fresh
macOS 15 ARM64 and Windows 2025 x64 instances for regression. Only its ordered jobs can
advance the run.
Never rerun a publication attempt. Inspect existing tags, drafts, receipts
and registry state before another authorized release.

### Protected tag push

Use only the authorized publisher and the reviewed, merged tree. Protect the exact
release tag against update and deletion. Limit tag creation and workflow changes
to trusted operators. Restrict each of these environments to that exact tag,
disallow admin bypass, and keep PRs and branches out. No additional human
approval or main protection change is required for this path.

* `axiom-transfer-2105` is for hosted producers. For the dedicated acceptance
  machine, verify the exact `sdk-execute.yml@refs/heads/main` grant for this
  repository in the `nearcast-tx-release-service` group, the online registration
  `windows-ci-02` (463), a separate limited Session 1, hardware D3D12, WebGL2
  and MSVC 14.51. Keep both external consumer checks.
* `axiom-desktop-2105` gets only `AXIOM_DESKTOP_2105`, a separate single-use
  age identity generated outside the repository. Pin its public recipient as
  `AXIOM_DESKTOP_RECIPIENT` in `axiom-release-2105`. Keep the private identity
  absent from the organization, repository and all other environments.
  Before creating the tag, verify the exact environment restrictions, key
  ownership, distinct recipients, registration, toolchain and desktop readiness.
  A missing prerequisite blocks tagging. The runner checks the limited session
  before Web publication and again before accepting the sealed packet.
* Windows packaging and acceptance are separate.
  Only the protected `v2.10.5` push ships the Windows SDK, Demo and RN binaries
  without requiring Authenticode. Both producers preserve existing bytes and
  report `not-performed` for signing and signature verification. Payload checks,
  digests, Apple signing and the SSH registry receipt still apply.
  Other versions must stay blocked until qualified Windows signing is available
  on both producers. The signing policy requires the CurrentUser signing
  facility and the leaf DER SHA-256 pin in `AXIOM_WINDOWS_SIGNER_SHA256`.
  Sign before manifest creation and verify the shipped DLLs and Demo executable
  again before encryption.
* `axiom-verify-2105` gets only the current handoff identity. `axiom-release-2105` gets
  the same identity for publication. Generate one fresh X25519 pair with
  `age-keygen -pq=false` from age 1.4.0 in an isolated, trusted secret manager.
  Securely inject just the identity line as environment secret
  under the same exact `AXIOM_XFER_2105_` name declared in `sdk-execute.yml`.
  The [reusable workflow contract](https://docs.github.com/en/actions/how-tos/reuse-automations/reuse-workflows)
  requires `sdk-preview-release.yml` to pass that same name explicitly.
  Only the two tag environments supply its value. Keep the name absent from
  repository and organization secrets, the producer environment and nested RN.
  A required mapping catches omission. The protected push also checks for
  an empty value before assigning any build. Keep the matching public recipient
  for the signed receipt. Before decryption each consumer independently
  derives the public recipient and checks it against that signed identity.
  Retire only this run's two slots after delivery or abandonment.
* In `axiom-release-2105` pin `AXIOM_REGISTRY_SIGNER` to the authorized operator's
  OpenSSH Ed25519 public key (type and base64 only). Independently review the
  three registry tools and set `AXIOM_REGISTRY_TOOL_SHA256` to the result of
  `python3 -I -B tools/release/registry_receipt.py --pin` from that clean tree.
  Check the pin before invoking the reader. Confirm the existing publishing
  and notification inputs and HTTPS registry access. Only after qualification,
  set `AXIOM_RELEASE_MAC_POLICY` and `AXIOM_RELEASE_MAC_TARGETS` to exactly
  `hosted`. Clear the allowlist to block new releases. Pinning a local
  target also blocks this tag path.

Before tagging, compare the tested synthetic PR merge and its ordered parents to
the current main merge. Use a clean checkout outside the credential store.
The publisher uses an existing local npm login with authorized read visibility
of the whole scope, a trusted Node/npm installation, GitHub CLI and an existing
SSH signing agent. The example writes a public signed message outside the
worktree. Set FIRST to an empty string for existing packages. Include only
owner-confirmed first coordinates with verified creation rights.

```bash
FIRST='@mostorm/axiom-protocol@2.10.5,@mostorm/axiom-mcp@0.6.5'
python3 -I -B tools/release/registry_receipt.py \
  --tested-merge "$TESTED_MERGE" --checks "$PR_CHECKS_RUN" \
  --recipient "$AGE_PUBLIC_RECIPIENT" --public-key "$SIGNER_PUBLIC_KEY_FILE" \
  --first "$FIRST" > "$OUTSIDE_WORKTREE/receipt.txt"
```

The tool uses the installed npm client's own authentication from an empty
directory, TLS only, no project config, redirects or credential output. It
checks identity, a positive Web sample, all eight lists and exact versions.
For existing packages the list and tags must omit the version and the exact
endpoint must return only `this version doesn't exist: X.Y.Z` as its 404 error
with the requested version. Other missing-version messages stop publication.
Only an explicitly confirmed Protocol or MCP coordinate can use the two
matching missing-package responses. Unknown visibility and conflicts stop
the run. Read access cannot prove publishing rights.

For a separately authorized release, use that exact message as the entire
annotation of one new protected version tag on the verified commit within
one hour. Never push an empty message or a lightweight tag. The workflow
verifies the detached SSH signature inside the message, the actor, tool pin,
package and first-creation scope, recipient, tag, SHA, tree, PR gate and unique
first push run. It performs the full regression once in this same tag run
and rechecks all eight coordinates with the publisher before the first write.

### Scope and recovery

The checked-in [release plan](../../sdk/release-plan.json) selects RN by exact
SDK version. Omit `reactNative` for the default Web, Protocol and MCP plan.
An old selection expires on a bump. This candidate explicitly selects all five
RN packages. The separate `unsignedWindows` decision also expires. Fresh
tag-only secret names, rules and pins are still required for a new candidate.

The pre-tag signer checks operator authorization, existing refs, releases and
active runs, exact creation and immutability rules, environment restrictions,
named handoff mappings, key isolation and public pins before the authenticated
package checks. This is a metadata check. Independently confirm the desktop
grant and live session. Only the assigned runners can prove possession and
produce real consumer receipts. The signed tree and coordinate list control
the optional RN lane, artifact collection, registry writes and notification.
A native-only release still builds every native slice, checks the packed Mac
framework and runs its C consumer. The four native Demos use same-checkout
local vendor inputs independently of registry publication.

The formal regression runs once with its own verification identity. Build 0
fixtures cannot replace positive Build artifacts. RELEASE G0/G1 keep their
release cadence and Mac coverage. The native installers feed both SDK ZIPs
and requested adapters. The Web consumer verifies the original Build again
before the draft. The downstream Web gate checks that receipt on Linux with
no release key, checkout or additional packaging.

Only bounded reads can recover from transient Web download interruptions.
Missing proof, conflicting digests and uncertain writes stop delivery.
The RN stage checks all five coordinates before writing any. It reconciles
an existing member only with the same sealed archive, Build, exact registry
integrity and latest tag. Failure never schedules another write or rebuild.
Inspect partial results under the original run. No fresh run may use a
different Build to continue an existing release. Treat capacity cancellation
with no assignment and no steps separately from a failed executed check.
Neither is a successful gate.

### First write and hardware acceptance for v2.10.5

Use one signed tag, one Build, one first attempt. The hosted regression, G0/G1,
Protocol proof, desktop readiness and verified Web producer precede the first
write. The hosted publisher compares the desktop recipient with its independent
pin, reads all eight coordinates over HTTPS and installs the local Web tarball.
It publishes only `@mostorm/axiom@2.10.5` under `latest` with restricted access
and checks registry metadata, downloaded integrity, installed files and root
exports. The manual `web-preview` channel retains its separate semantics.

Windows and RN production require that Web receipt. The hosted Windows producer
runs 33 tests and seals an additional test request to the desktop recipient.
The hardware job checks the exact packet, both ZIPs, DLL, adapter, revision,
run, attempt and Build. It only tests those bytes using the real interactive
adapter, installed and unpacked consumers and Demo. Consumer probes may compile
against the delivered SDK. No SDK rebuild, repack, publisher token, full-release
decryption identity or upload is available to this job. It returns the accepted
digest, removes the temporary scheduled task and clears the staging directories.

Before opening a GitHub draft, the publisher requires that exact acceptance,
restores the original Web bytes, recomputes the same-run receipt, reads back
the same package and checks the other seven coordinates again. Any ambiguity
or later failure stops further publication. Preserve the Web package, tag and
run and inspect the evidence before deciding recovery. Never publish Web again
or accept another run's matching version.

### Encrypted Actions exchange

Prepare the pinned age 1.4.0 archive before supplying any identity. Hosted
jobs stage it under runner temp. Only the dedicated desktop shares the public
archive across jobs, in the runner's sibling `axiom-age` directory. Ready can
populate a cold cache. Accept requires an offline hit. Every installation
checks size and SHA-256 again before extracting fresh executables. A corrupt
entry stops the job and requires inspection. Never cache unpacked tools or keys.

Preparation allows one signed HTTPS redirect from GitHub to
`release-assets.githubusercontent.com`. Only transient GET failures get up
to three attempts within 180 seconds total. Inspect the hop and error class
without recording signed URLs. The hosted Windows PR check runs both tools
from the verified download and then repeats offline. This does not establish
connectivity or desktop readiness on runner 463.

With RN selected, four producers encrypt 15 items, the verifier encrypts two manifests and
the Protocol job encrypts one tarball. Each uploads one `sealed.age` only.
In a public repository readers may download ciphertext and see its size.
Allow HTTPS to GitHub, its signed release and Actions download hosts and the
private npm registry for the publishing job. Pinned age archives are verified
before execution. The download client sends GitHub authorization only to the
API, accepts a single signed HTTPS hop to the allowed storage hosts and
checks artifact ID, digest, role, tag, repository, run, attempt, revision,
Build and each independent file digest. The extra desktop packet uses its own
role and recipient and never enters the 18-object delivery. Without RN there are 13 objects including Protocol. Protocol is restored
from its original job receipt before Web, before the draft and again for npm. Only nine ZIPs,
SHA256SUMS and release.json may be published on GitHub.

Producer cleanup runs on the producing machine even on failure. Check for
run-specific staging after a hard shutdown. Ciphertext expires after one day
even if cancellation interrupts cleanup. Retire the release, desktop and SSH identities
after delivery or abandonment. Never rerun an old build or silently rebuild
expired objects. No external storage, repository decryption key or mutable
fallback is used for tag pushes.

### Other modes

The existing manual publication modes still require protected refs, including
protected main for the standalone registry workflow. The registry-read
environment is branch-restricted and must never receive a publisher token.
Legacy preview, validation and manual Protocol recovery use the existing
private HTTPS store where applicable. Its write side requires create-only
PUT with If-None-Match: *, its read side uses GET without redirects, and
keys follow RUN/REVISION/{delivery,preview,protocol}/FILENAME. Those modes
cannot use the new tag's key or reissue a sealed candidate.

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
