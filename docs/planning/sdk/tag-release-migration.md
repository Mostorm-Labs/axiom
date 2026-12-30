# Protected tag release migration (in progress)

The new admission and artifact checks are an incomplete, read-only rehearsal.
They are not a publication gate and do not replace the existing SDK release
path, signing, sealed handoff, registry preflight or release receipt. Pure
version metadata PRs can now pass preflight without a version-specific slot,
but the current production tag path still requires one. Do not retire those
controls or use this rehearsal as release authorization.

`tag_admission.py` verifies the exact tag push or authorized tag retry, main ancestry,
annotated tag target, a fixed environment policy,
unpublished package coordinates and the existing version PR verifier. The
snapshot collector obtains these facts through authenticated read-only API
calls and rejects incomplete listings. It requires a successful Web PR gate for the exact tested merge and delegates the PR lineage and review
checks to `version_release.evidence`. It rejects concurrent or incompletely listed
tag runs while permitting completed earlier runs for a fresh Build and rechecks main and the tag ref after collecting evidence. Registry coordinates and optional package scope are read from the exact tagged commit, even if main advances. Later metadata-only PR runs do not replace the latest verification for the same PR and base; a later failed verification still blocks admission. A registry
result that cannot prove a package
version is available, including a first publication, is rejected.
The read-only admission token cannot establish that no draft exists: GitHub's
[release-list API](https://docs.github.com/en/rest/releases/releases#list-releases)
only lists drafts for a caller with push access. The prospective publisher
repeats duplicate detection with its scoped write token before any creation.

`artifact_inventory.py` checks same-run artifact identities, exact expected
names, producer receipts and downloaded bytes against GitHub's artifact digest.
It does not inspect package payloads, verify Apple or Windows signatures,
authenticate producer job results, authorize publication, or provide storage
confidentiality. Those checks and their trusted workflow integration remain
necessary before any cutover.

`package_inventory.py` binds the staged ZIPs to their producer digests and
reuses the existing SDK, Demo and native package verification. The local
`shadow_bundle.py` simulation joins admission, producer job results, artifact
digests and fixture packages, and deliberately never authorizes publication.
It does not prove product signatures, registry access or live runner behavior.

`upload_resume.py` contains a local recovery planner and an injectable upload
executor. Local tests use only in-memory transport. It accepts only a
verified original run/attempt/SHA/tag/Build and exact package digest set, then
selects missing assets in a draft. A foreign batch, mismatched existing bytes,
missing authenticated batch binding, incomplete listing or any attempted change
to a published release fails closed. The caller must authenticate the draft's
batch binding against the original same-run manifest and retrieve those original
artifacts; a plain caller-supplied JSON field is not evidence. `batch_manifest.py` checks the exact manifest bytes against an immutable same-run
artifact and successful verify-job steps. The workflow must guarantee the
verify job is its only successful uploader, with overwrite disabled. A narrow
GitHub upload/finalize transport and authenticated state reader exist; their
manifest checks are not connected to the production workflow yet. The reader
never forwards its GitHub token to redirected artifact storage. An empty draft
can be bound by an automatically generated manifest digest in its body, but
only after the immutable same-run Actions manifest is authenticated; the
manifest is uploaded before any package. Any other unbound or altered draft
requires investigation, not automatic overwrite.
Recovery uses the complete release list, not the by-tag endpoint, which GitHub
documents for published releases. It must run with a token able to see drafts.
`auto_release.py` authenticates the same-run manifest and checks for conflicting
GitHub releases before preparing the Web, Protocol and optional MCP candidates.
It publishes and reads back each private registry package before creating or
completing the GitHub batch. GitHub and registry credentials are separated
around the registry operation. In-memory tests cover partial registry success,
same-batch retry and foreign GitHub releases. The prospective workflow job has a
literal `false` condition until recovery and notification are fully integrated;
no live registry, real signatures or publication were exercised.
The encrypted producer packets and Actions batch manifest use the same
`AXIOM_RELEASE_RETENTION_DAYS` setting, defaulting to seven days and capped at
the repository's effective retention limit. Their creation times differ, so
the recovery window ends when the earliest required packet or manifest
expires. Missing or expired artifacts stop recovery. Only encrypted producer
packets and the public batch manifest are retained, never private keys or
plaintext credentials.

`round_evidence.py` derives recovery facts from the exact run, actor and
completed producer, regression, G0, protocol, package verification, manifest
and cleanup jobs. It checks actual CI-01/03 assignments and producer step order,
including the regression wait before signing or native staging. The optional `round-shadow` job runs this verifier with read-only GitHub
permissions after cleanup. The verify job emits the manifest only when the
shadow flag is enabled. Neither shadow job is a publication gate. Package signatures and artifact bytes remain independent requirements.

`trusted_run.py` supplies a read-only, prospective producer admission check:
it verifies the permitted actor, original run, source and control ancestry,
annotated tag, successful admission job and exact CI-01/03 assignment. It does
not allocate a runner or prove capacity. CI-01, 03 and the hosted Web, Protocol,
regression and routing jobs run it from a separate main-control checkout only
when the shadow flag is enabled. Existing host, capacity and concurrency checks
remain. In shadow mode, a separate read-only source workflow and the credentials
and identity jobs independently check
the admission output against their same-run hosted assignments, fixed public
recipient, version PR evidence and tagged source. They use the resulting
identity for this rehearsal without receiving a publication credential in
these checks; the native source, signing and production publication paths are
not yet converted. This is
an additional check on the old path, not yet the new production routing. In
shadow mode the regression gate accepts a later main only after the trusted
source job binds the exact tag, run, attempt and Build; it still rejects moved
tags, failed regression and mismatched evidence. The remaining production
identity and routing gates have not yet been converted.

## Parallel execution design

After source and release identity checks, the protected push owner now selects
the hosted coordinator without waiting for `regression-proof`. Web, Protocol,
CI-01 unsigned Windows and 03 Apple/Android compilation can therefore overlap
the full regression. A push selects the Apple producer only when the existing
approved policy returns `03`; another selection leaves the producer skipped and
blocks the delivery gate. CI-01 keeps its existing exclusive job and verifies
the unsigned batch before waiting for the same-run regression, while 03 checks
its runner identity, reserved marker and capacity before compilation.
The shadow owner and G0 route first authenticate the same-run source and assigned
host; owner selection is independent of regression, while G0 requires the
matching common regression proof. The legacy route remains in use otherwise.
The shadow Web and Protocol producers use the fixed producer environment and
recheck their authenticated same-run assignments before sealing with the public
recipient; this does not grant a signing or publication credential. In shadow
mode CI-01 also rechecks its authenticated assignment before each sensitive
stage, waits for the same-run regression before signing, and uses the same
original-host cleanup. The shadow Apple producer authenticates CI-03 before
unsigned compilation, rechecks source after regression and before staging, and
retains its original cleanup. These changes have only local fixture coverage;
live platform signing and cleanup remain unverified. The shadow delivery
verifier now authenticates the same-run handoff before using the fixed
receiving environment and retains the verified batch manifest. The prospective
GitHub and registry publisher reauthenticates this evidence and the batch; its
job remains disabled while recovery and notification are incomplete. With shadow
mode enabled, legacy push publishers are also disabled to prevent competing
publication paths. Keep shadow mode unset in production until cutover.

The prospective `parallel_policy.py` models read-only Web and Protocol work,
unsigned CI-01 work and Apple/Android work on `mac-ci-arm64-03-Gin` alongside
regression. It requires a same-run regression and unsigned batch before signing,
then G0, all producer results, package verification and cleanup before publish.
`wait-regression.cjs` tests a read-only same-attempt regression-proof wait,
including failures, cancellation, stale identities and main/tag movement. The
Python policy remains a fixture model. The actual Windows and Apple producer
jobs call the regression wait before signing or
staging, and retain their original failure cleanup. G0 still waits for the full
regression; release handoff, package verification, cleanup and publication stay
after their existing success gates. Local simulations do not establish live
runner exclusivity, capacity, platform signatures or failure cleanup.

The existing CI-01 signing step repeats the same-run regression check immediately
before signing. `parallel_native.compile_only` and `stage_compiled` split native compilation
from staging and compare the full install tree before staging. The protected
push producer calls them around the authenticated regression wait. The proof
string alone is not an authorization mechanism. These changes have only been
validated with local fixtures and have not been run on 03 or CI-01.
Manual publication modes no longer select the release owner; manual validation
remains available.

`fixed_config.py` resolves the public age recipient and optional MCP scope only
after source admission. The private age identity must be provisioned separately
in the fixed receiving environment; the existing offline restore compares the
identity-derived recipient with the admitted public value. This fixed-key
configuration is not yet used by the production tag path.

The optional `tag-admission-shadow.yml` is called from a tag push or tag retry
only when `AXIOM_RELEASE_SHADOW` is `true`. It checks the trusted main control
revision before checkout, holds read-only GitHub permissions, and receives only
`AXIOM_REGISTRY_READ_TOKEN` at the read-only check step. With the flag enabled, the SDK workflow waits for this admission and stops if it
fails. The later round-shadow evidence remains non-gating. Keep the flag unset
until the migration is explicitly ready for an authorized rehearsal; branches
and PRs cannot run either tag-only check.

## One-time configuration to plan and verify before cutover

- Keep the existing GitHub tag protections and environment restrictions in
  place. The new admission does not query rulesets, bypass actors or
  `github.ref_protected`; those settings are an external trust boundary and
  policy drift is not detected by this check. No administrator API identity,
  external policy service or per-release policy approval is needed.
  The release identity must not bypass tag creation, update or deletion
  protections: GitHub's release-create API can create a missing tag. The
  automatic path rechecks the annotated tag immediately before and after a
  create, but cannot make those checks atomic with the API call.
- Configure the fixed `axiom-release-preflight`, `axiom-release-producer`,
  `axiom-release-verify`, `axiom-release-publish` and `axiom-release-notify` environments with no
  administrator bypass and exactly one custom tag deployment policy named
  `v*`; provision a separately scoped read-only `AXIOM_REGISTRY_READ_TOKEN`.
  Verify environment, branch, tag, and token restrictions through the live API.
  Configure the fixed public `AXIOM_RELEASE_RECIPIENT` at repository scope (or
  identically in preflight and the control job's environment) and its
  matching private identity as `AXIOM_RELEASE_IDENTITY` only in the receiving
  and publishing environments; do not expose
  that identity to builders. Configure the scoped `AXIOM_NPM_TOKEN` only in
  the publisher environment, separate from the preflight read token.
- Configure fixed `axiom-release-recovery` and `axiom-release-recovery-notify`
  environments with no administrator bypass and exactly one custom branch
  policy named `main`. Recovery needs the scoped publisher identity and
  matching age private identity; its separate notification environment needs
  only the WeCom webhook key.
  The main-only manual recovery entry requires the original run ID, unchanged
  tag, original attempt and exact source SHA, authenticates all original job evidence, and
  reconstructs the original encrypted packet references. Missing or expired
  packets stop recovery; inspect the original run and registry and never move
  the tag or replace an existing different package or asset. Start a fresh
  Build only when all publication coordinates remain unoccupied.
  If `latest` has advanced, exact existing packages are verified without moving
  it; a missing older package uses a run-and-attempt-specific recovery tag.
- Configure the notification environment with only its WeCom webhook key and
  grant the isolated notification job commit-status write permission. A durable
  pending status is claimed before the webhook call, and a success status is
  appended only after WeCom accepts it. An interrupted or ambiguous webhook
  call remains pending and is never automatically resent; an operator must
  inspect that exceptional case, since the webhook has no idempotency key.
- Establish fixed protected signing and publisher environments, narrow GitHub
  permissions, approved signing identities and independent registry readback.
  No publication token may be given to the admission or untrusted build jobs.
- Complete the producer evidence, exact same-run artifact transfer, package
  validation, signature verification, publication serialization, duplicate
  detection, recovery and notification graph before switching production.

## Verification and rollback

Run the local tests for `tag_admission`, `tag_snapshot`, and
`artifact_inventory`, the existing version PR and release tests, and actionlint.
The rehearsal does not itself exercise a real registry, GitHub environment,
platform signing or publication. Any future protected rehearsal must use a
separately authorized candidate and read-only credentials; never rebuild or
rewrite an existing published tag.

Before a future cutover, document the exact reviewed main commit, environment
policies, credential scopes and full platform evidence. Revert the new admission
and publication workflow changes together on main to return to the previous
reviewed release path; do not alter an in-flight release, move a published tag,
or retry an ambiguous publication. Reconcile external state before any new
candidate. No environment, ruleset, secret or existing tag is changed by this
document or by the local code.
