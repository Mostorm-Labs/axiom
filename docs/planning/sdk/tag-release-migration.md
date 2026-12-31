# Tag-driven SDK release and migration

A version PR contains synchronized version metadata and receives the Web PR
checks. After it merges, an authorized maintainer creates an annotated `vX.Y.Z`
tag at that exact merge commit. The tag push starts the release workflow. The
read-only admission checks the repository, event, immutable tag target, main
ancestry, authorized actors, matching version PR and successful Web gate, fixed
environments and unoccupied selected registry coordinates. It does not query
the tag ruleset or `github.ref_protected`: real GitHub tag protection remains a
required external control. Main may advance after the version PR merges. PRs,
branch pushes and unrelated manual dispatches do not enter automatic publishing.

The workflow names `shadow-admission`, `round-shadow`, and
`tag-admission-shadow.yml` are retained for stable job evidence. They are now
required gates, not feature switches. Neither `AXIOM_RELEASE_SHADOW` nor
`AXIOM_AUTO_RELEASE_ENABLE` is needed. Historic version-specific jobs remain
for history; automatic tag runs skip those publishers and handoffs.

## Build, verify and publish

After admission, full regression runs alongside Web, Protocol, unsigned Windows
on CI-01, and unsigned Apple/Android on 03. The trusted hosted coordinator does
not wait for regression to choose these machines; existing exact runner,
capacity and exclusivity checks still apply. CI-01 waits for the same-attempt
regression before product signing; 03 waits before staging the compiled native
outputs and verifies the install tree has not changed. G0, the platform checks,
signature and package verification, and original-host cleanup remain mandatory
before release. Failure or cancellation blocks signing or publication as
appropriate and runs the existing cleanup. The publisher independently
reauthenticates the run, attempt, source, tag, Build, job results, signed
packages, immutable manifest and original artifact digests.

CI-01 uses the controlled AutoSigning `cer.cer` as its certificate baseline,
checking validity and code-signing use. Every signed output must have a valid
Authenticode signature by that certificate and a timestamp. This trusts the
controlled local certificate file and does not require a separately configured
fingerprint; protecting that directory and certificate is part of machine
administration. Apple packaging and verification retain the existing path. The current Apple
SDK code does not establish a Developer ID signature or notarization; this
change does not claim to add either. No publication token is forwarded to compilation jobs. The top-level
publisher and notification jobs run only after the reusable SDK build reports the
verified same-run batch and cleanup as successful. Each independently rechecks
the exact tagged control source and same-run evidence before receiving its own
repository credential. Environment secrets with the same name take precedence.
The publisher alone receives the private age identity and npm token; notification
uses a separate job and key.

The preflight reads only the package coordinates selected in the tagged
`sdk/release-plan.json`. Web and Protocol are required; MCP is checked only if
selected. A private registry 404 alone cannot distinguish a nonexistent package
from lack of permission and always stops admission. There is no per-version
first-publication acknowledgement or fixed `2.3.0` sample.

For a first Protocol or MCP package, the registry administrator may initialize
that package's namespace **without publishing an older version**, provided the
registry supports that operation. Before setting the attestation, independently
verify the namespace is empty, the authenticated metadata returns the exact
package name with explicit empty `versions` and `dist-tags`, the reader sees a
complete version list, the publisher can create versions, and the registry
prevents overwriting an existing version. Restrict creation and configuration to
authorized identities. Set the exact comma-separated package names in
`AXIOM_EMPTY_NAMESPACES` in both the preflight and publisher environments. This
is a one-time per-package attestation, not a version or digest approval. On
that same run the preflight and publisher each re-read the authenticated empty
namespace and exact version; the publisher attempts only the current verified
batch, and a denied write or any missing, hidden, inconsistent or occupied
metadata fails closed. Once the first version exists normal readback applies.
Do not set the variable merely because of a 404 or a successful login.

The [npm registry API documentation](https://api-docs.npmjs.com/) notes that
missing access can itself produce 404. The local read-only capability probe
reached `npm.nearhub.cc` using the
repository-documented `/etc/ssl/cert.pem`, but did not use production
credentials or establish the registry's empty-namespace, metadata completeness,
ACL or overwrite semantics. If the registry cannot expose and securely reserve
an empty namespace with those guarantees, this branch cannot safely bootstrap
it automatically. An administrator must first arrange a registry-specific
namespace/permission capability; do not publish a placeholder version or treat
an unknown response as absence. Unselected MCP requires no initialization.

A fresh Build for the same unchanged tag is a new workflow dispatch on the tag
with `publish_release=true` and `reviewed_sha` equal to the tagged SHA. The new
run number supplies the new Build. Its source and all selected coordinates must
still be unpublished. A GitHub Actions re-run may use a later attempt, including
by another authorized maintainer; rerun all required jobs so every proof and
artifact belongs to that attempt. A partially successful publication must not
be replaced with a new Build: use same-batch recovery instead. No path moves a
tag, overwrites different published bytes or combines attempts.

The SDK reusable workflow fails closed when a formal build lacks its verified
production, cleanup or ready proof; new tag callers also require successful
publication and notification. A retry on an existing immutable tag loads the
caller workflow from that tag, so it does not gain a caller-level assertion
added later on main. Operators must inspect the exact publisher and notification
jobs and their receipts even if that older caller reports success.

## Same-batch recovery and notification

The manual **Recover verified release batch** workflow runs from `main`. For
`resume`, provide the original tag, source SHA, source run and exact source
attempt. It authenticates the original producer, regression, package and cleanup
jobs and restores that attempt's encrypted packets and manifest. It checks all
registry candidates and existing release bytes before uploading missing original
bytes, and reads back the result. Already published identical registry versions
are accepted. If `latest` has since advanced, it is not moved backwards; a
missing older version is published using a unique recovery dist-tag. Any
conflicting bytes, changed tag, incomplete listing, unknown registry state or
foreign batch stops recovery.

The encrypted Web, Windows, Apple, Protocol and metadata packets and public
manifest share `AXIOM_RELEASE_RETENTION_DAYS`, default 7, capped by the GitHub
repository retention policy. They are created at different times, so the
recoverable window ends when the earliest required artifact expires. Private
keys and plaintext credentials are never retained as artifacts. If an original
artifact is missing or expired, inspect the original run and external registry
state; do not replace published bytes or move the tag. A fresh Build is safe
only if all selected publication coordinates remain unoccupied.

Normal and recovered publication send WeCom after successful readback. The
notification claim is bound to the original batch and recorded before sending;
a success record is appended after acceptance. An explicit WeCom rejection is recorded as not delivered and permits an independent retry. A timeout or invalid response can leave delivery
unknown, because the webhook has no idempotency key. It is never blindly resent.
Use the same recovery workflow with `delivered` or `not-delivered` only after
checking the actual WeCom delivery and selecting the exact successful publisher
run and attempt. `delivered` records completion; `not-delivered` records that
observation and permits a separate `notify` invocation, which sends at most
once. `notify` also covers a notification that never started. These operations
check the original batch and completed publisher and do not rebuild or upload
product bytes. Notification recovery currently requires the original manifest
and encrypted artifact references still to be available; investigate expired
artifacts rather than guessing or resending.

The formal current-main Web-only route has its own notice after the Web job
successfully publishes and reads back the installed package. It identifies only
Web, the version, Build, install command and original Actions run. It does not
announce Protocol or the other SDKs. Its status claim is tied to that original
run, and the protected `axiom-release-notify` environment supplies the existing
repository robot key. The Web route and the full release route are mutually
exclusive; neither this notice nor its recovery invokes MosAPI.

For a failed or interrupted Web notice, use **Recover formal Web notification**
on protected main with the exact original `source_run`. `notify` sends only if
the completed publication and its readback are verified and no successful or
ambiguous claim exists. A confirmed webhook rejection permits a retry. If the
request or completion record has an unknown result, inspect WeCom first and use
`delivered` or `not-delivered` to record the observation before any retry. These
operations never rebuild or publish packages. Runs predating this notice path
are ineligible for recovery; this workflow is not a backfill mechanism.

## One-time configuration before enabling this workflow

No online configuration is changed by this branch. The five required fixed GitHub environments and one optional MosAPI
environment are:

| Environment | Allowed custom deployment policies | Secret or purpose |
| --- | --- | --- |
| `axiom-release-preflight` | tag `v*` | Source and registry admission using repository `AXIOM_NPM_TOKEN` for authenticated reads |
| `axiom-release-producer` | tag `v*` | Build and seal with the public recipient; no publisher credentials |
| `axiom-release-verify` | tag `v*` | `AXIOM_RELEASE_IDENTITY` for isolated artifact verification |
| `axiom-release-publish` | tag `v*`, branch `main` | `AXIOM_RELEASE_IDENTITY`; release and authenticated same-batch recovery using repository `AXIOM_NPM_TOKEN` |
| `axiom-release-notify` | tag `v*`, branch `main` | Normal and recovery notification using repository `WECOM_ROBOTS_KEY` |
| `axiom-release-mosapi` (only when enabled) | branch `main` | Verified optional MosAPI mirroring using repository `MOSAPI_TOKEN` and a fixed deployment journal |

Each applicable environment must use custom deployment policies, have administrator bypass
disabled, and have no additional reviewers or protection rules; admission
verifies the exact policy set and fails closed if it is missing or different.
Grant the GitHub Actions token only the job-level permissions shown in the
workflow: preflight and publishing use deployments read for environment policy
and scoped namespace-variable verification; publishing also needs contents write
and read-only Actions/checks. Notification needs statuses write and read-only
contents/Actions/checks; the optional MosAPI job alone needs deployments write
for its fixed journal. The
public `AXIOM_RELEASE_RECIPIENT` repository variable must match the age private
identity supplied to the verification and publishing environments. Set the
optional retention variable and check the effective repository cap. The
registry query uses the existing publication identity, which may have write
permission; the verified admission step performs only authenticated reads. It is
passed by name only to the eligible tag admission job and injected into the
registry query only after source verification. It is never forwarded to builds.
Verify the registry token's scope, the WeCom destination, CI-01 signing certificate and
platform signing identities without exposing them to build jobs.

When `MOSAPI_ENABLED=true`, also configure `MOSAPI_PRODUCT_ID=659`, the fixed
main-only `axiom-release-mosapi` environment and a suitably scoped repository `MOSAPI_TOKEN`.
The admission validates this optional environment only when enabled; a disabled
mirror never receives credentials or performs writes. The listener accepts the
new completed publisher or exact successful recovery, rechecks the original PR,
run/attempt, tag, batch manifest, asset digests and completed publisher before
exposing its token, and verifies eight downloaded files before delivery. A
fixed-environment deployment journal serializes each tag and prevents repeat
uploads; a lost write acknowledgement remains pending for explicit operator
reconciliation. The release notification is sent separately once; the new
MosAPI path does not send a second WeCom message. Historical legacy delivery
keeps its old journal and rules. See [MosAPI operations](../../sdk-mosapi.md).

The existing environments `axiom-release`, `axiom-transfer` and `axiom-verify`
were observed to allow only `v2.10.1`, while `axiom-registry-read` allowed only
`main`; they cannot be assumed to satisfy these policies. An administrator must
compare and deliberately configure the applicable exact names above, configure only
the required scoped credentials, and verify policies before merging or using
the new path. Old environments and historical controls may remain for old
workflows. Do not create an automatically unprotected environment or give
candidate code repository administration access.

Keep real tag creation, update and deletion protections and the trusted main
branch controls. Ensure the Actions identity cannot bypass tag protection: the
GitHub release-create API can create a missing tag, and before/after tag checks
cannot make the API operation atomic. This workflow does not detect policy
drift. No external policy service, administrator API token, per-release
approval, per-version environment or handoff receipt is required by the new
path.

## Verification and rollback

Run the Python release and CI test suites, Node routing tests, actionlint and
historical classifier replay locally. Synthetic tests use fake GitHub, registry
and webhook transports and cannot prove live GitHub environment behavior,
private registry permissions, hosted/self-hosted capacity, real platform
signatures, product notarization, external publication or WeCom delivery. The
manual historical PR replay workflow is separate and never blocks ordinary PR
checks; it has no scheduled trigger.

For rollback, stop new release starts, reconcile any in-flight publication and
external registry state, then revert the reviewed workflow and associated
control changes together. Restore the prior reviewed environment and credential
mappings only through the normal administrator process. Never move a released
tag, overwrite a published package or change an active release while rolling
back. If publication is partial, retain the original batch until recovery is
resolved. Do not use a new Build to replace occupied coordinates.
