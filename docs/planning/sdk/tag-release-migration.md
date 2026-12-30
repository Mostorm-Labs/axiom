# Protected tag release migration (in progress)

The new admission and artifact checks are an incomplete, read-only rehearsal.
They are not a publication gate and do not replace the existing SDK release
path, signing, sealed handoff, registry preflight or release receipt. The
current version PR still requires the existing version-specific rotation.
Do not retire those controls or use this rehearsal as release authorization.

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

The optional `tag-admission-shadow.yml` is called from a protected tag push
only when `AXIOM_RELEASE_SHADOW` is `true`. It checks the trusted main control
revision before checkout, holds read-only GitHub permissions, and receives only
`AXIOM_REGISTRY_READ_TOKEN` at the read-only check step. It has no dependency
edge to the existing publisher: a rehearsal failure does **not** stop that
publisher. Keep the flag unset until the migration is explicitly ready for an
authorized rehearsal; no branch, PR or manual event can run the shadow job.

## One-time configuration to plan and verify before cutover

- Protect `v*` tags with an active repository ruleset that restricts updates
  and deletions without bypass actors, and restrict tag creation to maintainers.
  The rehearsal accepts the exact `refs/tags/v*` rule with no exclusions.
- Configure the fixed `axiom-release` environment with no administrator bypass
  and one custom tag deployment policy named `v*`; provision a separately
  scoped read-only `AXIOM_REGISTRY_READ_TOKEN`. Verify environment, branch,
  tag, and token restrictions through the live API before using them.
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
