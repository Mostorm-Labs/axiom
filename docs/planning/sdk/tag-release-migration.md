# Protected tag release migration (in progress)

The new admission and artifact checks are an incomplete, read-only rehearsal.
They are not a publication gate and do not replace the existing SDK release
path, signing, sealed handoff, registry preflight or release receipt. Pure
version metadata PRs can now pass preflight without a version-specific slot,
but the current production tag path still requires one. Do not retire those
controls or use this rehearsal as release authorization.

`tag_admission.py` verifies the exact protected tag event, current main,
annotated tag target, a fixed environment policy, a repository tag ruleset,
unpublished package coordinates and the existing version PR verifier. The
snapshot collector obtains these facts through authenticated read-only API
calls and rejects incomplete listings. It requires a successful first-attempt
Web PR gate for the exact tested merge and delegates the PR lineage and review
checks to `version_pr.evidence`. A registry result that cannot prove a package
version is available, including a first publication, is rejected.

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

## Parallel execution design

After source and release identity checks, the protected push owner now selects
the hosted coordinator without waiting for `regression-proof`. Web, Protocol,
CI-01 unsigned Windows and 03 Apple/Android compilation can therefore overlap
the full regression. A push selects the Apple producer only when the existing
approved policy returns `03`; another selection leaves the producer skipped and
blocks the delivery gate. CI-01 keeps its existing exclusive job and verifies
the unsigned batch before waiting for the same-run regression, while 03 checks
its runner identity, reserved marker and capacity before compilation.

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

The optional `tag-admission-shadow.yml` is called from a protected tag push
only when `AXIOM_RELEASE_SHADOW` is `true`. It checks the trusted main control
revision before checkout, holds read-only GitHub permissions, and receives only
`AXIOM_REGISTRY_READ_TOKEN` at the read-only check step. It has no dependency
edge to the existing publisher: a rehearsal failure does **not** stop that
publisher. Keep the flag unset until the migration is explicitly ready for an
authorized rehearsal; no branch, PR or manual event can run the shadow job.

## Independent tag protection policy service (not deployed)

GitHub's ruleset history and version APIs require repository Administration
write permission, and the read-only current ruleset response does not disclose
its bypass actors. A ruleset ID or timestamp alone therefore cannot prove that
an administrator-reviewed no-bypass policy remains in force. The current
admission fails closed when that evidence is unavailable.

`policy_attestation.py` implements only the consumer side of an alternative:
a separate, controlled service checks the current ruleset with an isolated
GitHub App identity, then signs a short-lived conclusion. The service needs
repository Administration write permission to read the complete GitHub response;
that is real write authority even when its implementation only performs GETs.
The App credential and signing key must remain inside the service, never in
candidate code, producer jobs, publishers, or GitHub Actions secrets. Restrict
its installation to this repository, protect and audit its deployment and
access, and revoke it when no longer needed.

Before issuing an allow, the service must independently authenticate the exact
trusted release workflow invocation, verify the live repository, tag target,
main SHA, run, first attempt and Build, and fetch the complete active repository
ruleset including an explicitly empty bypass list, exact tag coverage, and
update/deletion restrictions. It must not sign on unknown, missing, partial or
stale evidence. It must bind those identities and the caller's fresh random
challenge to a signed allow, and expire it within 120 seconds. The caller
verifies the signature against a separately pinned public key from protected,
reviewed configuration; it never trusts a key delivered with the response. A
fresh request is required immediately before any external publication, alongside
all existing same-run, tag, package, regression and cleanup gates. Short-lived
claims do not lock settings or eliminate a concurrent administrator change.

A one-time setup must deploy and independently review the service, restrict its
App installation and network access, establish a reviewed public-key pin and key
rotation/revocation procedure, and verify its live failure modes. The local
module has no service transport, no OIDC authorization implementation, no
production key, and no publication integration. Until those exist and are
verified, the new release path must reject admission; the existing publisher
has not been replaced. Do not provision these resources as part of local tests.

## One-time configuration to plan and verify before cutover

- Protect `v*` tags with an active repository ruleset that restricts updates
  and deletions without bypass actors, and restrict tag creation to maintainers.
  The rehearsal accepts the exact `refs/tags/v*` rule with no exclusions.
- Configure the fixed `axiom-release-preflight`, `axiom-release-producer`,
  `axiom-release-verify` and `axiom-release-publish` environments with no
  administrator bypass and exactly one custom tag deployment policy named
  `v*`; provision a separately scoped read-only `AXIOM_REGISTRY_READ_TOKEN`.
  Verify environment, branch, tag, and token restrictions through the live API.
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
