# SDK verification and release builds

See the [Actions inventory](../../docs/actions-inventory.md) for direct callers, maintenance modes and retired paths.

Dispatch **Axiom SDK and demo release** on main with all defaults for a full verification without publication. The workflow SHA and positive parent run number identify all packages. Use a fresh run for every new compilation. For manual dispatch on a different ref, pass the full reviewed SHA as reviewed_sha. Standalone native dispatch accepts main on main or the full selected SHA as tag. Standalone builds use Build 0.

| Machine | Local verification roles |
| --- | --- |
| mac-ci-arm64-02 (490) | Web and Chrome, Apple device and simulator, Android arm64 and x86_64, native SDK packaging |
| mac-ci-arm64-03-Gin (666) | Manual validation, standalone native and protected native packaging |

Both Macs can also produce the sealed native packet for an approved tag. Run physical-device
qualification and ink soak independently when needed. A formal Windows SDK release requires an interactive
CI-01 session. The desktop tests cover the adapter and Demo. Physical IME
and touch qualification remain separate.

## Replaying PR selection

PR checks and Hosted Windows workspace tests each own a separate concurrency
group per PR, head, run and attempt. GitHub can replace a pending member
[even with in-progress cancellation disabled](https://docs.github.com/en/actions/how-tos/write-workflows/choose-when-workflows-run/control-workflow-concurrency).
The read-only `pr-superseded.yml` observer runs on the default branch. After
checking the live non-draft head it admits a cancellation job to each older
attempt's exact group. It never checks out PR code or contributes a gate receipt.
Verify actual cancellation after rollout with two successive heads on a PR
touching both entries. Check each old run's conclusion and the new gate separately.

Run `python3 tools/ci/classify.py BASE_SHA HEAD_SHA CHANGED_FILE_COUNT` with both commits available. For #228, `python3 tools/ci/classify.py eda4978b4^1 eda4978b4^2 2` selects only `ci`. The PR workflow still runs `classify` and `pr-gate`. The simulator flag only matters when Apple is selected.

The classifier compares both versions of known workflows to isolate pre-checkout checks and main routing jobs. Changes outside those blocks keep the owning workflow checks. Release changes run contract and packaging tests on hosted Linux. The trusted Apple controller uses paths alone and never reads PR workflow bodies. Mixed changes combine their scopes, including both sides of renames. Missing or inconsistent diffs select all lanes. Ordinary main pushes run none of the three regression workflows.

Standalone server checks consume the verified Web archive on Ubuntu. For a
Headless combination the Linux producer runs the same server check once and
the hosted Mac verifies its receipt before running live native consumers.
See [PR routing and transfer evidence](../../tools/ci/pr-routing.md) for the
reviewed single-queue path and its exclusions.

## Scope and trust

All Linux checks, including reusable, manual and release workflows, use GitHub-hosted Ubuntu runners.

Only luckievan can request local validation builds in a public repository. A private repository may set AXIOM_LOCAL_ACTOR to designate its operator instead. Review the selected SHA before dispatching. Release tags must point to current main and match the logical version. For v2.10.12 only the protected tag push can publish the complete SDK. Web preview publication remains a separate explicit main dispatch. Keep organization runner and workflow write access restricted. An author able to edit the workflow can also edit its conditions.

Automatic PR checks run on hosted Linux and Windows. Linux checks the logical Apple contract. PR checks use ci-sdk.yml and ci-native.yml independently of the release workflow. PRs never use 464 or release handoff. For a local-first verification, two read-only sibling workflows handle Web, iOS and the Apple adapter on either eligible Mac and desktop SDK tests on Windows 463. Hosted controllers wait up to 300 seconds for Mac or 180 seconds for Windows for assignment and allow 90 more seconds to confirm cancellation. After local dispatch only confirmed unassigned cancellation selects hosted checks. A missing dispatch receipt blocks release. An assigned failure, ambiguous run or uncertain cancellation blocks the gate. PRs and the separate manual verification profile use unqualified Build 0 for SDK regression.

The main Mac pool uses Default with self-hosted, macOS and ARM64. Before checkout it uses Actions read access to check the assignment for its own run attempt. Both the job and the hosted controller require group 1 and the exact registered pair (490, mac-ci-arm64-02) or (666, mac-ci-arm64-03-Gin). A wrong assignment fails the gate. Main and release checks use separate assignment proofs. Neither proof authorizes a PR job. Persistent locked-asset caching stays on 490.

Main Mac regression selects Python once before staging inputs. It checks `/Library/Frameworks/Python.framework/Versions/3.12/bin/python3` first and uses `/opt/homebrew/opt/python@3.12/bin/python3.12` only when the first path is missing. The runner account needs native arm64 CPython 3.12 with ssl, venv, ensurepip and zlib, and a readable `/etc/ssl/cert.pem`. A failed probe or build stops the job. Both staging steps and both temporary virtual environments use the same resolved executable. Cleanup remains independent of that selection.

### Optional CI-03 public cache preparation

On idle `mac-ci-arm64-03-Gin` (666), use the runner account, its normal HOME,
an approved clean main checkout and the verified ARM64 Python 3.12. The cache
must be a real directory owned by that account without group or other write
access. Stop on an ownership or permissions error. No elevation is needed.

```bash
cache="$HOME/Library/Caches/axiom-ci-public-v1"
python3 -I -B tools/ci/mac_node.py --mac-node-seed "$cache"
python3 -I -B tools/ci/mac_node.py --check-mac-node-seed "$cache"
```

The second command is offline. Run both from the checkout root. During a
candidate build the admitted controller runs its installer in the product
tree, checks the archive against that commit's `deps.lock.json` and verifies
the binary version before activation. Only an absent or invalid seed needs HTTPS to nodejs.org
(10 seconds to connect, 20 seconds below 64 KiB/s, 180 seconds including retries).
No executable or npm state is shared. The first admitted public checkout warms
`fonts/` under that directory using reviewed Git blob IDs, as on CI-02.
Confirm both `Verified cached font` lines and `Verified cached node-v24.18.0`
on a subsequent authorized run.

For offline compatibility replay on an ARM64 development Mac with the pinned
archive and the original #477 commits available locally, run
`python3 -I -B tools/release/tests/test_mac_candidate.py "$cache/node-v24.18.0-darwin-arm64.tar.gz"`.
This checks the original argument rejection, the corrected split checkout and
both same-version controls. Hosted tests use a small executable fixture and
need no history or Mac download.

Identity and common regression run on hosted Ubuntu. Protected pushes bind
the approved execution to the entry, tag, main tip, Build and first attempt.
RELEASE G0 runs on Linux. One macOS ARM64 job builds the native packages,
seals the approved bytes and runs RELEASE G1 and the Apple reference suite
in a separate checkout of the same commit. This checkout needs full history
because G1 reads the pinned descriptor from before the schema refreeze.
The job always includes the iOS device and simulator,
two Android targets and their separate manifests. A cancelled or unassigned
job blocks the release. The previous standalone regression profile still
requires the complete Build 0 Apple receipt on manual verification.

On manual runs, separate Ubuntu controllers dispatch one read-only child per portable validation using the reviewed ref, commit, parent run and Build. Protocol consumer checks on ordinary verification and Web preview validation, Web preview validation itself and standalone Build 0 Apple/Android checks are portable too. Each uses the same locked tools, packages, checks and release cadence on either lane.

The manual controller waits up to 120 seconds for incomplete job listings while the bound child is active. An incomplete listing cannot authorize success, cancellation or fallback. Duplicate candidates, wrong identities and terminal children without proof fail closed. The controller uses the child job creation time, including time before the first poll. After 300 seconds queued it requests cancellation of that isolated child run only. Only confirmed unassigned cancellation permits one matching hosted run. A runner assignment, in-progress status or recorded steps latch the local execution. Failed checks, unexpected identities, missing or ambiguous children and cancellation uncertainty block the gate. Controller logs include the job URL, elapsed seconds, host and active step. Assigned jobs retain execution timeouts. Dispatch Native SDK verification queue with the exact SHA as tag and probe enabled for a nonpublishing G0 queue drill on normal and deliberately unmatchable labels.

## Native validation before enabling local release builds

After merge, use **Native SDK verification queue** on main twice, sequentially.
Set `tag` to the full current main SHA, `target` to `02` then `03`, leave
`probe` false and leave the controller fields blank. Use a fresh run each time.
The pinned checks cannot fall back. Confirm the parent and child run IDs,
first attempt, main SHA and tree, the exact group and runner ID, five locked
native builds, consumer, ZIP digests, G1, logical Apple reference and cleanup.
These Build 0 runs use the production packaging path without credentials,
delivery, signing service or publication. They do not prove sealed transfer.
Review the new registry tool pin before a separately authorized tag rollout.
Existing version-specific environment and tag restrictions remain in force.

Check free space on the workspace, runner temp and /private/tmp before scheduling.
12 GiB is the rehearsal floor. Allow additional space for NDK, full history and
native staging. An operator can reserve a host with `~/.axiom-mac-reserved`.
Pin the other host before queueing during maintenance or night sampling.
A reservation or insufficient space after assignment fails the job. Never
interrupt ADB, delete another run's files or retry the same attempt.
Protected producer jobs stay in one run. If both machines are busy they queue.
Cancel a stalled candidate as a whole and inspect its jobs before any new run.

## Mac selection and rollout

Use administrator-controlled Actions variables. No controller polls the
organization runner inventory. GitHub distributes a single local request
among matching free registrations. Before rollout verify the two ARM64 Macs
are the only eligible members in Default, including offline workers. Add
`axiom-delivery-490` only to 02 and `mac-ci-arm64-03` only to 03. A missing
pin can strand later jobs. Test both labels before enabling a full build.
A protected push runs common regression on hosted Ubuntu. The single native
producer runs the Apple checks against the candidate. Full SDK production uses
Ubuntu 24.04 x64, the approved Apple runner and windows-ci-01 for
the signed Windows SDK and Demo. Windows 2025 remains available for
nonpublishing validation and the separate regression workflows.
A failure cannot fall back to a different machine.

| Variable | Purpose | Default |
| --- | --- | --- |
| AXIOM_MAC_POLICY | Main, SDK and native verification | local-first |
| AXIOM_PR_MAC_POLICY | Reviewed PR override | inherits AXIOM_MAC_POLICY |
| AXIOM_RELEASE_MAC_POLICY | Formal tag, npm, protocol and preview publication | 02 |
| AXIOM_RELEASE_MAC_TARGETS | Comma-separated approved targets, e.g. `02,03,hosted` | empty, publication blocked |

Choose `02`, `03`, `hosted`, `auto` or `local-first`. Auto sends a share
directly to hosted (leading SHA nibble 0–3 for main and reviewed PRs, run ID
modulo eligible target count for SDK). The local pool has no machine order.
Local-first uses hosted only after 300 seconds queued and confirmed
unassigned cancellation if hosted is approved. Explicit release choices
never fail over. The hosted coordinator owns protected Linux work. The sealed Apple selector
is frozen separately. Manual publication with private storage retains its hosted owner. Failures after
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

* `axiom-transfer-2122` is for hosted producers. Give them the public
  recipient only. No additional test recipient or environment is needed.
* Windows production requires a verified, timestamped pair from CI-01.
  The historical v2.10.12 waiver cannot satisfy the current receipt checks.
  See [Windows release prerequisites](#windows-release-prerequisites).
* `axiom-verify-2122` gets only the current handoff identity. `axiom-release-2122` gets
  the same identity for publication. Generate one fresh X25519 pair with
  `age-keygen -pq=false` from age 1.4.0 in an isolated, trusted secret manager.
  Securely inject just the identity line as environment secret
  under the same exact `AXIOM_XFER_2122_` name declared in `sdk-execute.yml`.
  The [reusable workflow contract](https://docs.github.com/en/actions/how-tos/reuse-automations/reuse-workflows)
  requires `sdk-preview-release.yml` to pass that same name explicitly.
  Only the two tag environments supply its value. Keep the name absent from
  repository and organization secrets, the producer environment and nested native builds.
  A required mapping catches omission. The protected push also checks for
  an empty value before assigning any build. Keep the matching public recipient
  for the signed receipt. Before decryption each consumer independently
  derives the public recipient and checks it against that signed identity.
  Retire only this run's two slots after delivery or abandonment.
* In `axiom-release-2122` pin `AXIOM_REGISTRY_SIGNER` to the authorized operator's
  OpenSSH Ed25519 public key (type and base64 only). Independently review the
  three registry tools and set `AXIOM_REGISTRY_TOOL_SHA256` to the result of
  `python3 -I -B tools/release/registry_receipt.py --pin` from that clean tree.
  Check the pin before invoking the reader. Confirm the existing publishing
  and notification inputs and HTTPS registry access. Only after qualification,
  set `AXIOM_RELEASE_MAC_POLICY` to `local-first` and `AXIOM_RELEASE_MAC_TARGETS`
  to `02,03` for a single Default group assignment. To reserve one machine for
  Android observation, set both values to the other machine (`02` or `03`).
  Two `hosted` values retain the previous route. Clearing the allowlist blocks
  new releases. Never change the policy mid-run. The native producer receives
  the public recipient only. It cannot decrypt the packet or publish.

Before tagging, compare the tested synthetic PR merge and its ordered parents to
the current main merge. Use a clean checkout outside the credential store.
The publisher uses an existing local npm login with authorized read visibility
of the whole scope, a trusted Node/npm installation, GitHub CLI and an existing
SSH signing agent. The example writes a public signed message outside the
worktree. Set FIRST to an empty string for existing packages. Include only
owner-confirmed first coordinates with verified creation rights.

```bash
FIRST=''
python3 -I -B tools/release/registry_receipt.py \
  --tested-merge "$TESTED_MERGE" --checks "$PR_CHECKS_RUN" \
  --recipient "$AGE_PUBLIC_RECIPIENT" --public-key "$SIGNER_PUBLIC_KEY_FILE" \
  --first "$FIRST" > "$OUTSIDE_WORKTREE/receipt.txt"
```

The tool uses the installed npm client's own authentication from an empty
directory, TLS only, no project config, redirects or credential output. It
checks identity, a positive Web sample, all selected lists and exact versions.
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
and rechecks every selected coordinate with the publisher before the first write.

### Scope and recovery

The [release plan](../../sdk/release-plan.json) selects optional packages by
exact SDK version. The default private set is Web and Protocol.
The `reactNative` key is rejected for every version. RN packages are private local Demo inputs.
Set `mcp` to the SDK version to request the separately versioned MCP tarball.
The historical `unsignedWindows` entry grants no signing exemption.
Every candidate still requires its own reviewed tag-only names, rules and pins.

The pre-tag signer checks operator authorization, existing refs, releases and
active runs, exact creation and immutability rules, environment restrictions,
named handoff mappings, key isolation and public pins before the authenticated
package checks. The hosted jobs establish actual key possession and produce
the consumer receipts. The signed tree and coordinate list control
the optional MCP path, artifact collection, registry writes and notification.
A native-only release still builds every native slice, checks the packed Mac
framework and runs its C consumer. The four native Demos use same-checkout
local vendor inputs independently of registry publication.

On protected pushes, the common result alone cannot open publication.
Producers run the complete SDK regression on the positive Build, with
the same locked dependency set, consumers, installers and sealed files
used for delivery. The verifier restores and checks the package set.
The first Web write requires those results and the original machines'
cleanup receipts. The GitHub publisher checks Web again before opening
a draft. The downstream Web gate checks that receipt on Linux without
a release key, checkout or additional packaging.

Only bounded reads can recover from transient Web download interruptions.
Missing proof, conflicting digests and uncertain writes stop delivery.
Inspect partial results under the original run. No fresh run may use a
different Build to continue an existing release. Treat capacity cancellation
with no assignment and no steps separately from a failed executed check.
Neither is a successful gate.

### Historical first write and hosted Windows checks for v2.10.12

The v2.10.12 plan selects Web and Protocol, both existing private packages.
RN, MCP and standalone Headless are outside this release. The 12 sealed
files comprise nine ZIPs, two manifests and Protocol.
The publisher derives Web from the verified JS SDK ZIP. Only the nine
ZIPs, SHA256SUMS and release.json go to GitHub Release.

Use one signed preflight receipt, one protected tag, one Build and one first
attempt. The hosted regression, G0/G1, Protocol proof, package verification
and cleanup receipts precede the first write. The hosted publisher reads
both coordinates over HTTPS and installs the local Web tarball.
It publishes only `@mostorm/axiom@2.10.12` under `latest` with restricted access
and checks registry metadata, downloaded integrity, installed files and root
exports. The manual `web-preview` channel retains its separate semantics.

Windows production precedes the Web write. Further publication requires its receipt. The hosted Windows producer
runs all 34 named SDK tests, including the public adapter, window input and
DLL lifetime checks. The Win32/D3D12 WARP check stays in the hosted regression.
External consumers exercise the installed SDK and the extracted SDK ZIP.
Both receipts must pass for the same clean revision, full version and DLL
digest. The SDK and Demo ZIPs must contain that DLL. The producer compares
both ZIP digests again before encryption. Any mismatch stops delivery.

Before opening a GitHub draft, the publisher requires the verified artifacts,
restores the original Web bytes, recomputes the same-run receipt, reads back
the same package and checks the remaining selected coordinates again. Any ambiguity
or later failure stops further publication. Preserve the Web package, tag and
run and inspect the evidence before deciding recovery. Never publish Web again
or accept another run's matching version.


Prepare the pinned age 1.4.0 archive before supplying any identity. Hosted
jobs stage it under runner temp. Every installation checks size and SHA-256
again before extracting fresh executables. A corrupt
entry stops the job and requires inspection. Never cache unpacked tools or keys.

Preparation allows one signed HTTPS redirect from GitHub to
`release-assets.githubusercontent.com`. Only transient GET failures get up
to three attempts within 180 seconds total. Inspect the hop and error class
without recording signed URLs. The hosted Windows PR check runs both tools
from the verified download and then repeats offline.

There are nine public ZIPs, two release manifests and one private Protocol
tarball. Add one private MCP tarball when selected.
Windows seals the SDK and Demo together. Apple and Android compile concurrently on the same producer and join before sealing.
Each role uploads exactly one `sealed.age` with one-day retention. The
independent native manifest and logical Apple reference uploads contain
verification evidence only. In a public repository readers may download
ciphertext and see its size. The client sends authorization only to the
GitHub API, follows one signed HTTPS hop, and checks artifact ID, digest,
role, tag, repository, run, attempt, revision, Build, configuration, locks
and each file digest. Restore Protocol from its original receipt before
Web, before the draft and for npm. Only nine ZIPs, SHA256SUMS and release.json
may be published on GitHub.

Producer cleanup runs on the producing machine even on failure. Check for
run-specific staging after a hard shutdown. Ciphertext expires after one day
even if cancellation interrupts cleanup. Retire the release and SSH identities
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

## PR evidence and scope

The PR gate accepts an edited title or body on main and integration/axiom-w10-w24
only after checking the original hosted run, the linked PR and live merge SHA,
actor, repository, base, head, file count, attempt and all job pages. A
forwarded gate cannot serve as the original. Incomplete, failed or superseded
evidence cannot authorize a merge. Changing the base requires fresh verification.
Draft events check the diff and classifier and deliberately leave a failing
formal gate. Marking ready starts verification even without another commit.
The P1 Windows workflow checks the installed native DLL and independent Windows SDK when selected.

Web and Windows have separate SDK calls. MCP consumes the same-run Web receipt
as soon as Web succeeds. The final gate checks both calls when selected.
Native Apple checks remain in manual verification and protected release regression.

The version shortcut reproduces SDK and MCP patch changes independently
from base blobs. It checks generated
declarations, literal test identities and package metadata. The merged
checkout must pass the identity job. Different bytes, file modes or partial
sets retain normal consumer checks. Unrelated paths retain their own checks
in a mixed change. Publication qualification remains independent.

CLI changes run CTest with the macOS Native SDK and the portable Windows
profile. Headless ownership changes run the real Native multiboard test.
The DLL and native consumers use a single CMake graph. WARP remains independent.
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
| sdk-preview-release.yml validation or preview | sdk-execute.yml on main subject to the selected policy |
| rn-sdk-release.yml native validation or SDK queue child | rn-execute.yml on main for owner, native or validation. Both filenames preserve runner authorization and queue identity. Neither publishes RN. |

The Axiom Mac subset of **Selected workflows** is below. Never replace the
shared Default list with this subset. Inventory other repositories, Linux,
existing Windows groups, low-frequency workflows and in-flight callers first.
Full releases require a separate Windows group grant described below.

```text
Mostorm-Labs/axiom/.github/workflows/main-local-mac.yml@refs/heads/main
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
UI and supply its complete commit in reviewed_sha (native standalone uses tag).
A main-only default remains available. For formal publication the selected
version tag must still resolve to the approved main tip, match sdk/version.json
and pass protected-ref, latest regression, capability and environment gates.
No force update, rerun or substitution of main sources. A tag change blocks
subsequent delivery. Cleanup still uses the selected owner and original run.
API reads and publication cannot be atomic. Keep tag mutations locked during
delivery. Inspect existing drafts and package receipts after any interruption.

For a local full manual build use protected main or the protected publication
tag at the current main SHA. Supply that exact reviewed_sha on attempt 1.
The operator and control workflow must match the reviewed source. Ubuntu owns
the private transfer and publication steps. Neither `rn-execute.yml` nor any
self-hosted Mac receives `AXIOM_STORE_TOKEN`; manual native builds seal the
four native SDK ZIPs with pinned `age` (`vars.AXIOM_APPLE_RELAY_RECIPIENT`) into
`sealed.age`, and the dedicated hosted Ubuntu `apple-relay` job (`environment:
axiom-apple-relay`, `secrets.AXIOM_APPLE_RELAY_IDENTITY`) verifies the live
source, unique successful producer job, attempt, SHA, tree, artifact digest,
inner `binding.json`, and all four ZIP manifests, file lists and member SHA-256
digests via isolated `python3 -I -B guard/tools/release/local_delivery.py relay-apple`
before any create-only private upload. AXIOM_MAC_POLICY selects
validation and the approved AXIOM_RELEASE_MAC_POLICY / AXIOM_RELEASE_MAC_TARGETS
pair selects publication (02 / 02, 03 / 03 or local-first / 02,03). The native
producer checks the live repository job, Default group 1, runner ID, labels,
commit and tree before building. Organization inventory access is unnecessary.
Manual staging never authorizes encrypted tag inspection. The standalone
Apple queue child has 315 minutes within its 355-minute controller, leaving
time for admission, unassigned cancellation and cleanup. Direct native
production keeps its independent 360-minute limit.

Before rollout verify 02 has axiom-delivery-490 and 03 has mac-ci-arm64-03.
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

### Windows release prerequisites

The release wrapper calls `sdk-execute.yml@main`. Only the protected tag
push or an explicitly authorized full tag publication dispatch can schedule
`build-windows`. Keep the existing version-specific restrictions, signed
pre-tag receipt, registry tool pin and version PR checks. A version bump
still requires its own reviewed release configuration. The v2.10.12
recovery path remains limited to its original artifacts.

Before enabling the next release, the operator must verify these settings.

* Permit the direct job definition
  `Mostorm-Labs/axiom/.github/workflows/sdk-execute.yml@refs/heads/main`
  in `windows-build-signing`. Keep other workflow grants intact. The job
  requires registration 464, windows-ci-01, and shares the `axiom-ci01`
  concurrency group with the standalone workflow.
* Maintain the controlled CI-01 AutoSigning installation and confirm the dedicated
  non-admin Session 1 identity and idle console. The public `cer.cer` is the
  signing trust anchor, as in NearCast. Each run derives its own digest from
  that certificate, checks its validity and code-signing usage, and binds it
  to the snapshot; no separately configured fingerprint is needed.
* Keep the installed endpoint from rehearsal 27. Its three files and
  byte-for-byte checks are unchanged. The release service records the
  returned instance GUID before handing the instance to the existing
  timeout and cleanup code. A failed record stops only that instance.
* Protected pushes need no relay configuration. The v2.10.12 verify
  environment and its identity are restricted to that exact tag, which
  rejects manual rebuilds. Manual registry preflight supplies no signed
  recipient. Never extend that historical identity to another ref.
  Only for a separately authorized manual publication, prepare a dedicated
  age pair. Set the public repository variable `AXIOM_WINDOWS_RELAY_RECIPIENT`
  and restrict the `axiom-windows-relay` environment to the exact protected
  release tag with no bypass. Keep `AXIOM_WINDOWS_RELAY_IDENTITY` solely
  in that environment. The hosted Linux relay needs the existing HTTPS
  store settings. It checks the key, artifact ID, digest, run, source,
  Build and signed receipt before create-only PUT of the two original ZIPs.
  A protected push uses only the signed receipt recipient and existing
  verifier and publisher environments.

CI-01 has read-only repository and Actions access. It checks the live tag,
main, reviewed control SHA, run and checkout before the desktop rounds,
signing and handoff. It uses the positive parent Build throughout the
[rehearsed product procedure](https://github.com/Mostorm-Labs/axiom/actions/runs/52427864373).
The service checks the signed archive digests against both the repack and
final consumer evidence and seals just that pair. Cleanup failure blocks
publication. Missing assignment, a busy desktop, failed signing or stale
evidence never selects another producer. The hosted verifier and publisher
continue to bind the delivered bytes to the same SHA256SUMS and release.json.
MosAPI consumes the SDKs and metadata from GitHub. The Demo stays on GitHub. Never rerun a failed build or
substitute rehearsal outputs for a publication retry.

### Windows CI-01 standalone rehearsal

The maintainer can manually rehearse Build 0 on current main or the reviewed
head of open same-repository PR #288 targeting main. Automatic PR events
never qualify. For #288, compare the full independently reviewed SHA with
the live head before each command. Use that literal SHA for both jobs.
After either head changes or the PR closes, the branch path stops.

```powershell
$sha = '<reviewed 40-character PR head>'
gh workflow run windows-ci01.yml -R Mostorm-Labs/axiom --ref luckievan/ci01-preinstalled -f mode=deploy -f expected_sha=$sha
# Only after successful runner acceptance at this SHA
gh workflow run windows-ci01.yml -R Mostorm-Labs/axiom --ref luckievan/ci01-preinstalled -f mode=rehearse -f expected_sha=$sha
```

Admission checks the live run, Git checkout, workflow and branch SHA,
including open PR identity and the latest same-head deployment job and
acceptance step for branch rehearsal. It repeats before both desktop
rounds and between unsigned UI acceptance and signing. Read access to
Actions and pull requests is scoped to deploy and rehearse. Keep the
reviewed branch under maintainer control throughout dispatch. In-workflow
checks cannot protect against replacement of the workflow itself.

On main, rehearse with an empty expected SHA. Neither path publishes.
The separate ci01-session branch accepts only preflight mode with its exact dispatch
SHA. It checks out three pinned scripts, reports compatibility, and cannot
start a desktop task, build or sign.

On windows-ci-01 the service requires an active, unlocked Session 1 console.
It checks the approved RX local account by default, or an explicitly pinned
AXIOM_UI_SID, and checks the console owner, service separation and non-admin
membership individually. Scheduler and known worker checks are snapshots.
Keep the console idle. Failed prerequisites skip dependent checks.

#### One-time Axiom desktop endpoint provisioning (CI-01 only)

The previous temporary registration failed with access denied. The
[failed run](https://github.com/Mostorm-Labs/axiom/actions/runs/52257065924/job/161601672420#step:13:50)
stopped at registration. RX [waits for the desktop and checks the same build](https://github.com/Mostorm-Labs/NearCast/blob/5734f061ccae206752593715761e1c188c19b313/docs/VERSIONING.md#L54-L56).
Its installed launcher's internal trigger is unknown. Axiom uses its own
on-demand endpoint. Deployment and rehearsal are exclusive manual jobs.
Keep the console idle and unlocked with the selected ordinary user in
session 1. Restrict this runner to trusted jobs.

For signing diagnostics only, the authorized maintainer can manually select
`mode=diagnostic` with the exact reviewed `expected_sha` on the same-repository
open PR 288 branch. This signs real but disposable, inert x64 DLL/EXE
fixtures compiled from fixed source in a fresh service-private directory.
It repeats live admission and readiness, runs EXE then DLL synchronously with one
file per private queue, and deletes each fixture before the next admission.
The job PowerShell invokes the local wrapper directly and checks Authenticode,
the signer pin and timestamp in the same shell. Job tokens are excluded.
Python compiles, checks the original and signed PE bytes and removes samples.
Only a verified result or an isolated output failure with confirmed cleanup
can reach the second admission. Both signature and timestamp receipts are
required. A shared failure stops the run and later steps show as skipped. No input
file, archive, UI run, deployment, publication or upload is accepted.
Success applies only to the fixtures. Product signing still requires its
own deployment acceptance, desktop evidence and matching product hashes.
A startup or unclassified failure does not establish that the batch ran.

After review and merge, compare the main tip to the approved merge SHA.
From the authorized maintainer CLI, run once for that SHA (PowerShell):

```powershell
$sha = gh api repos/Mostorm-Labs/axiom/git/ref/heads/main --jq .object.sha
$sha
# After comparing against the approved merge
gh workflow run windows-ci01.yml -R Mostorm-Labs/axiom --ref main -f mode=deploy -f expected_sha=$sha
```

The deploy job verifies an existing installation only. Missing endpoints stop before creation. Creating a protected directory and
registering an interactive task for a different user with an explicit
security descriptor may require a local administrator. No password,
system policy change or global permission grant is needed. The runner
must be able to query, run and stop the fixed task and create, write and
delete its own inbox file. The desktop can read the inbox. Installation
uses only the Axiom directory and task. Matching installs are checked
again. Foreign, partial or busy installs stop deployment. Setup attempts
rollback on failure only for a new installation. Inspect leftovers after
interruption before proceeding.

For first installation, use an existing local administrator on CI-01 in
a fresh trusted Axiom checkout at the same reviewed commit. Confirm the
checkout identity and clean status before running the installer. It
requires exactly one matching runner service and resolves its identity
locally. Do not use a service account for the interactive console.

```powershell
git rev-parse HEAD
git status --porcelain
# Only for the matching clean checkout under 64-bit Windows PowerShell
powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File .\.github\desktop\deploy.ps1 -LocalSetup
```

Only local installation can proceed with a command marker present.
It checks workers, tasks and endpoint inventory and stops on query errors.
It registers or verifies a triggerless low-privilege task and returns
without starting it or writing a request. A text match cannot establish
desktop activity. Removal and service deployment still stop on
`idle-marker-present` or `idle-marker-query` before provisioning or probes.
Readiness, both UI rounds and pre-sign checks stop on `MARKER_PRESENT`
or `MARKER_QUERY_FAILED`. Investigate before proceeding, even after a
successful local installation.

RemoteSigned is process scoped. Group policy still applies. If blocked,
stop. Local installation alone does not establish service access. Run
the authorized deploy job for acceptance after local setup. It checks
installed bytes, task policy and directory permissions, then verifies a
random challenge exit code and stops a second waiting instance under the
runner identity. Neither probe launches a build or signs anything.
Do not rehearse until acceptance passes. To roll back while idle from
the original clean installation commit, use the same local command with
`-LocalSetup -Remove`. Removal refuses an unexpected task or extra files.

An always-run rehearsal step can recover a recorded packet and stop only
the recorded instance after cancellation. Hard runner termination can
prevent cleanup. The scheduler limit is 22 minutes. Check stale state
manually if the runner cannot confirm exit.

Each rehearsal checks the installation before building and before each
handoff. A missing deployment, busy endpoint or stale ticket stops the run.
The runner exclusively creates a two-minute admission ticket for one
random packet and starts the fixed task with no arguments. The task checks
the packet, launcher template and build identity. The service waits up to
23 minutes, validates the existing per-packet receipts, closes its ticket
and removes only its own packet. The task remains installed. A stale or
busy endpoint requires operator inspection, never automatic replacement.
Read-only branch checks do not prove this deployment works.

The [RX wrapper](https://github.com/Mostorm-Labs/NearCast/blob/6d554360fab46530e4948771e8863e92b53ce6fb/scripts/Invoke-NearCastAuthenticode.ps1#L29-L77)
accepts EXE and MSI. Axiom verifies DLL support independently for every batch. Axiom validates
the fixed AutoSigning path, file types, absence of redirects, public leaf validity, code signing
EKU. The signer is compared against the run-local digest of that leaf for each
signed executable and for packaged binaries, including a timestamp check.
A preflight pass does not authorize execution. Like RX, Axiom trusts the managed
CI-01 installation at `C:\DevTools\AutoSigning`. It snapshots the three
files for this run, checks the installed files again and compares their
service-private copies before use. This detects mid-run changes but cannot
authenticate an installation already compromised before the snapshot.
No separate tool approval or source ACL is required.
It does not require a CurrentUser private key association.

Only after the limited desktop passes the adapter, consumers, Demo HWND
object checks and visible draw/undo/redo pixel checks does the rehearsal job
invoke the wrapper directly in the job shell after clearing job tokens.
It signs axiom_example.exe first, then axiom.dll, each in its own service-only
tool directory and single-file all_files queue. Both verified outputs must
match their receipts before either tested original is replaced. A tool failure, skipped DLL, modified PE
payload, invalid signature, wrong signer or absent timestamp stops the run.
The service rebuilds manifests, verifies the same signed bytes in all three
archive positions and repeats desktop and consumer tests before cleanup.
No shared signing queue, RX checkout or shared Python cache is modified.
