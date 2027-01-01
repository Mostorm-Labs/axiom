# Promote a verified SDK candidate

Use the reviewed release tools on protected `main` with a clean checkout, a
repository administrator's existing `gh` login, and read access to
`npm.nearhub.cc` via the exact token entry in `~/.npmrc` or `NODE_AUTH_TOKEN`.
Fetch current main before running these commands. The default source is its
exact GitHub commit. Use `--sha <40-hex-commit>` on `candidate` to pin another
reviewed commit on main that contains this workflow. Keep the ordinary version
PR for synchronized version changes. A release uses the selected tree and
its actual checks. It does not need the old PR's merge or check history.

Prepare the [reviewed Chinese changelist](../../sdk-version-pr.md) with the
version PR. The candidate uses the exact Git blob from its selected commit
and retains its canonical body in the verified batch manifest. The operator
checks the previous publication and highlights any further product changes
before a new candidate. Review those changes and amend the same file if needed.
The promotion and recovery paths never refresh the baseline or call an AI.
Legacy manifests and notification claims keep their original format.

Choose **one** scope per available npm version. For the full release:

```sh
python3 -m tools.release.promote candidate v2.12.7-rc.1
# After the candidate run succeeds
python3 -m tools.release.promote promote v2.12.7-rc.1
```

For a different, Web-only version (illustrative):

```sh
python3 -m tools.release.promote candidate web-v3.1.0-rc.1
python3 -m tools.release.promote promote web-v3.1.0-rc.1
```

After failure, cancellation or timeout, wait for the candidate run to finish.
Increment the ordinal by one. For a transient issue, pass `--sha <original-commit>`
to reuse the reviewed source. For a code fix, merge it and fetch main first.
Either way the new candidate gets a fresh run and Build.
Run `promote` with that exact candidate name when green. Never rerun build
jobs, move tags or mix candidates. No version rollback or repeat version PR
is needed. A pending, successful or superseded candidate cannot be replaced.

Both paths use the existing `sdk-preview-release.yml` run number for Build.
The suffix selects a candidate. For example, RC 2 in Build 259 produces SDK
`2.12.7.259` and npm `2.12.7`. Neither the delivery nor recovery run number
changes the product. A candidate cannot publish or send release notices.
The terminal job checks the selected scope, actual success and cleanup.
The Web route verifies Web consumers and a clean installation, retains the
original tarball and records a digest manifest. It does not build native
SDKs or publish Protocol, MCP, a GitHub Release or MosAPI.

For both scopes, `promote` dispatches `sdk-candidate-verify.yml` on protected
main. This read-only GitHub-hosted job verifies the original ZIPs, bindings,
file hashes and manifest against the successful candidate. It needs no release
secrets. The operator checks the exact workflow run, actor, control SHA, hosted
job, steps and receipt against the original candidate, Build, run, attempt,
manifest and artifact metadata. Only the small manifest ZIP is downloaded
locally. The operator rechecks the tags and vacancy before the atomic push.

An existing green candidate can use this workflow after it lands on main.
Keep its tag, SHA and Build. If the local wait was interrupted, append
`--verification-run <id>` to the same promotion command with the exact check
run printed by the operator. It must be the same administrator and main tip.
Never run two promotion processes. If a previous push is uncertain, check
both protected refs and delivery status first.

The atomic Git push creates the formal annotated tag at the same SHA. The canonical message binds the scope,
candidate, SHA, run, attempt, Build and manifest SHA-256. Its push invokes only
`release-recovery.yml` (full) or `web-delivery.yml` (Web). Each rechecks this
binding before restoring the original files and uploading the verified bytes.
Only the operator can create tags. No runner receives the administrator login.

If the push response was lost, repeat the same command to inspect existing
refs. Do not issue an independent workflow dispatch. For a failed delivery
run, use the **winning candidate name**:

```sh
python3 -m tools.release.promote resume v2.12.7-rc.1
python3 -m tools.release.promote resume web-v3.1.0-rc.1
```

This retries only the delivery run on the immutable formal tag. Active or
successful deliveries are left alone. If no run is visible, inspect the event,
workflow and environment before taking further action. After promotion,
never start a new candidate for the same version. Verify package bytes and
readback, Release assets for full delivery, notification status and the
separate MosAPI receipt when enabled.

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
change does not claim to add either. No publication token is forwarded to compilation jobs. The separate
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

## Candidate file visibility

Both scopes use flat Actions artifacts. In a public repository anyone with
artifact read access can download candidate files before promotion. A candidate
may therefore contain **only** the approved release ZIPs, original Web npm
tarball, selected Protocol package, release metadata and batch verification
data. Web-only retains the npm tarball and verification data. Each upload uses
an explicit per-role file list. Never upload a workspace, credential, private
input, signing material or diagnostic dump. Each role carries a binding.json
with the original run, attempt, Build, source, tag, role and SHA-256 digests.

The hosted producer and verifier compare the successful admission step output
with the current job and runner context. Publisher and recovery jobs authenticate
the original batch independently. The operator checks the Actions artifact
digest, exact members, role binding and file hashes before promotion. A
different file, tag, attempt or Build stops delivery.

Use source and controls containing this change for a new direct-file candidate.
Legacy recovery checks out the original source and keeps its pinned age tools
and key for encrypted artifacts. Preserve existing environment settings and
recovery keys. No new credential or hosting change is needed.

## Same-batch recovery and notification

The manual **Recover verified release batch** workflow runs from `main`. For
`resume`, provide the original tag, source SHA, source run and exact source
attempt. It authenticates the original producer, regression, package and cleanup
jobs and restores that attempt's original files and manifest. It checks all
registry candidates and existing release bytes before uploading missing original
bytes, and reads back the result. Already published identical registry versions
are accepted. If `latest` has since advanced, it is not moved backwards; a
missing older version is published using a unique recovery dist-tag. Any
conflicting bytes, changed tag, incomplete listing, unknown registry state or
foreign batch stops recovery.

The Web, npm, Windows, Apple, Protocol and metadata artifacts and public
manifest share `AXIOM_RELEASE_RETENTION_DAYS`, default 7, capped by the GitHub
repository retention policy. They are created at different times, so the
recoverable window ends when the earliest required artifact expires. Private
keys and plaintext credentials are never retained as artifacts. If an original
artifact is missing or expired, inspect the original run and external registry
state. Never replace published bytes or move a tag. A new Build after a
failed candidate is allowed only before promotion with all coordinates free.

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
and original artifact references still to be available; investigate expired
artifacts rather than guessing or resending.

For Web-only notices, run `web-notification-recovery.yml` on protected main.
Use the formal Web **delivery** run ID as `source_run` or the historical Web
publication run ID for a pre-migration release that supported notices.
The workflow verifies the publisher's readback and reuses the original
candidate notification claim, install command, Build and run link. Use
the original candidate source and Web package digest recorded by its build
to verify the Web changelist against the promoted manifest digest even after
artifact expiry. This check requires no additional publication permissions. Use
`delivered` or `not-delivered` only after confirming an ambiguous response,
then `notify` only if delivery is still outstanding. This cannot upload
a package. Legacy Web preview and historical recovery stay separate.
The new wrapper rejects the retired `web_formal` and `publish_release`
manual publication switches.

## One-time configuration before enabling this workflow

Before the first candidate, install two active repository tag rulesets for
the selected refs. Restrict creation to the built-in repository administrator
role (role 5, always bypass for creation only). Forbid updates and deletions
with no bypass, including administrators. Protect `v*`, `web-v*` and
`axiom-slot-*` or the corresponding exact refs. Existing exact `v2.12.7`
rules cover only the formal tag. Keep them and add candidate and slot coverage.
Each command atomically creates its tag and the next immutable
`axiom-slot-X.Y.Z-N` tag. Both scopes compete for the same slot. A retry
and promotion also compete for the same next slot. Losing the race creates
neither ref. The tool checks protection on the candidate, formal tag and both
relevant slots. Do not create, remove or advance slot tags manually.

Enable the Web policies only when needed. The old `v*` pattern matches full
candidates and formal tags, but excludes `web-v*`. Add that tag pattern only
to preflight, publish and notify. Leave the branch `main` policies intact for
recovery. No changes to production settings are made in this PR.

The fixed environments are:

| Environment | Allowed custom deployment policies | Secret or purpose |
| --- | --- | --- |
| `axiom-release-preflight` | tag `v*`, tag `web-v*` for Web | Source and registry admission using repository `AXIOM_NPM_TOKEN` for authenticated reads |
| `axiom-release-producer` | tag `v*` | Build and stage approved files without publisher credentials |
| `axiom-release-verify` | tag `v*` | `AXIOM_RELEASE_IDENTITY` only for legacy encrypted artifact verification |
| `axiom-release-publish` | tag `v*`, branch `main`, tag `web-v*` for Web | `AXIOM_RELEASE_IDENTITY` for legacy decryption only. Release and same-batch recovery use repository `AXIOM_NPM_TOKEN` |
| `axiom-release-notify` | tag `v*`, branch `main`, tag `web-v*` for Web | Normal and recovery notification using repository `WECOM_ROBOTS_KEY` |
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
identity retained for historical verification and publishing. New full candidates
keep the public recipient as a routing setting and do not load the private key. Set the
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
new completed publisher or exact successful recovery, rechecks the candidate binding,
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
cannot make the API operation atomic. The operator checks the rules again before promotion. No external policy service, administrator API token, per-release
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
