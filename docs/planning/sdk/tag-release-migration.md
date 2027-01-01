# Release a verified SDK version

The normal release action is an administrator merging one
[reviewed version PR](../../sdk-version-pr.md) into protected `main` on GitHub.
Use a two-parent merge. Include the complete SDK version sync and exactly one
canonical Chinese changelist for the new version. Its reviewed header selects
`full` or `web`. Finish the [one-time setup](#one-time-configuration-before-enabling-this-workflow)
first. There is no workstation, second approval, candidate command or formal
tag command in the normal path.

## From merge to delivery

1. Before merge, the trusted base planner reconstructs the submitted and tested
   version changes. Only `classify`, `identity` and `pr-gate` run for a pure sync.
   No Web or native compilation occurs. A missing or malformed note stops a
   version-only submission before build dispatch. Mixed changes cannot qualify.
2. A push changing `sdk/version.json` on main wakes `sdk-candidate-verify.yml`.
   The read-only job checks the push boundaries, exact signed merge, unique
   same-repository PR, administrator merger, pre-merge gate and its actual
   jobs, parents and tested tree. It repeats the base reconstruction on Git
   objects and reads the note from the merged SHA. Direct pushes, squash or
   rebase merges, reruns and unmerged PRs cannot authorize a release.
3. The separate main-only writer authenticates the configuration, stable
   publication baseline, GitHub drafts and published releases, private registry
   vacancy and tag inventory. A newer stable package blocks both transitions.
   It atomically creates `vX.Y.Z-rc.1` or
   `web-vX.Y.Z-rc.1` and `axiom-slot-X.Y.Z-1` at the exact merge commit.
   This push starts `sdk-preview-release.yml`. Only this workflow assigns Build.
4. Its successful first attempt and terminal scope check wake the same
   `sdk-candidate-verify.yml` via `workflow_run` on protected main. The verifier
   rechecks the original version PR behind rc.1, authenticates the exact
   candidate run, required jobs, signing and cleanup
   evidence, and checks the original ZIPs once against the manifest, reviewed
   notes, producer receipts, bindings and file digests. The writer independently
   recomputes the expected receipt using only metadata and the small manifest,
   checks the exact successful hosted verification job and its annotation, then
   rechecks authority, vacancy, winning candidate and current main. A change to
   the control tip during a transition stops it. If main advanced during the
   build, the original must remain an ancestor with identical workflows, release
   tools, version, note and packaging inputs. The source is never retargeted.
5. One atomic push creates the corresponding formal annotated tag and next slot.
   The canonical binding carries the original scope, SHA, run, attempt, Build
   and manifest SHA-256. Full tags invoke `release-recovery.yml`, publishing
   the original Web and Protocol npm packages, GitHub Release and single WeCom
   notice after readback. A successful publisher completion invokes
   `sdk-mosapi.yml` for the verified mirror. Web tags invoke `web-delivery.yml`
   for only the original Web npm package and its WeCom notice.

Both automatic transitions use GitHub-hosted Ubuntu. Neither runs a compiler
or contacts the signing machines. Both check the two created refs and wait for
a unique same-repository push run with the exact workflow, tag, SHA, actor,
attempt and actual receiving job. A tag alone cannot establish success. Check
the linked run to completion and the separate MosAPI receipt for a full release.

## Failure and manual recovery

Stop and inspect the exact refs, run and channel receipts on a lost response,
inactive workflow, skipped job, missing run or unconfirmed start. Never move a
tag, create a slot manually, blindly dispatch production or replay the merge.
A failed, cancelled or timed-out **candidate build** permits the administrator
to create the next ordinal after checking vacancy and reviewing any fixes on
main. Only this case allocates a fresh Build. The same protected completion
listener handles that new candidate. Keep the changelist current.

Use the reviewed tools from a clean, up-to-date main checkout with the existing
administrator `gh` login and scoped registry read access. If no first tag was
created, reconcile and verify the exact merged version, gate and protections
before manual candidate creation. If verification or promotion failed, keep
the successful candidate. The manual verification dispatch remains read-only.
Use the exact successful manual check ID with `--verification-run` if interrupted.
An automatic receipt belongs to its own live run. Do not race a running writer.
These are separate recovery examples, never a normal sequence.

```sh
python3 -m tools.release.promote candidate v3.1.0-rc.2 --sha "$REVIEWED_SHA"
python3 -m tools.release.promote promote web-v3.2.0-rc.1
python3 -m tools.release.promote resume v3.1.0-rc.2
```

After formal tag creation, `resume` targets only a failed delivery of that
winning candidate, reusing the original Build and bytes. Active or successful
runs are left alone. If a delivery run is missing, investigate the push and
workflow first. See [same-batch recovery](#same-batch-recovery-and-notification)
for full publication and either notification path.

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
the original batch independently. The hosted verifier checks the Actions artifact
digest, exact members, role binding and file hashes before promotion. A
different file, tag, attempt or Build stops delivery.

Use source and controls containing this change for a new direct-file candidate.
Legacy recovery checks out the original source and keeps its pinned age tools
and key for encrypted artifacts. Preserve existing environment settings and
recovery keys. The tag credential is isolated from handoff and delivery.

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

Keep all existing tag protections. Add two active **repository tag** rulesets
with exactly `refs/tags/v*`, `refs/tags/web-v*` and `refs/tags/axiom-slot-*`,
without exclusions. One restricts creation to repository administrators
(role 5, always bypass for creation only). The other forbids updates and
deletions with **no bypass**, including administrators. Existing exact-version
rules do not extend to new releases. Both scopes compete for the same
immutable slot, as do a retry and promotion. Git pushes two refs atomically
without force or a sequential fallback.

Create `axiom-release-promote` with only the **branch** `main` allowed, no admin
bypass and no other protection rules. Do this before enabling the writer.
The verifier reads its policy before the writer can request the environment.
Configure the following only in this environment.

- `AXIOM_TAG_PUSH_TOKEN` is an expiring, fine-grained PAT for the designated
  repository administrator, limited to this repository with Contents read/write
  and implicit Metadata read. Authorize it for the organization. Grant no
  Actions, Workflows or Administration write permission. GitHub cannot scope
  Contents write to tags alone. Protect main and limit access to this credential
  accordingly. The observed main rules prevent deletion and force pushes.
  They do not enforce PR reviews. Treat changes to main and its workflows as
  changes to trusted code. The runner checks the authenticated user ID and current admin
  role, and never persists the token in checkout or embeds it in a URL.
- `AXIOM_TAG_AUTHORITY` is a nonsecret environment variable. As that same
  administrator, run the read-only command below once after reviewing both
  rulesets. Store its single output line. The pin binds the actor and ruleset
  IDs, UTC modification times and exact policy. GitHub can hide
  [bypass lists on metadata-only reads](https://docs.github.com/en/rest/repos/rules#get-a-repository-ruleset).
  The setup command requires visible lists. Actions checks the pin and any
  visible lists again. After a ruleset or identity change, review and repin.

```sh
python3 -m tools.release.tag_authority "$CREATION_RULESET_ID" "$IMMUTABLE_RULESET_ID"
```

The workflow's own token has only read permissions. GitHub
[does not start push workflows for GITHUB_TOKEN pushes](https://docs.github.com/en/actions/how-tos/write-workflows/choose-when-workflows-run/trigger-a-workflow).
Use a human administrator merge that produces a real main push. The scoped
PAT creates both pairs as an authorized user, so the existing admission,
publisher and MosAPI actor checks still apply. Each push begins a new event
chain. There is no recursive verification dispatch.

Add `web-v*` as a **tag** policy to preflight, publish and notify before Web
delivery. Keep existing policies. Check the release environments, repository
secrets and variables below. No workflow manages any of these settings.

The fixed environments are:

| Environment | Allowed custom deployment policies | Secret or purpose |
| --- | --- | --- |
| `axiom-release-promote` | branch `main` | Pinned tag identity and policy described above |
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
used for admission and a separate main registry preflight after source verification. It is never forwarded to builds.
Verify the registry token's scope, the WeCom destination, CI-01 signing certificate and
platform signing identities without exposing them to build jobs.

Full automatic releases require `MOSAPI_ENABLED=true`, `MOSAPI_PRODUCT_ID=659`, the fixed
main-only `axiom-release-mosapi` environment and a suitably scoped repository `MOSAPI_TOKEN`.
Disabling the mirror stops new automatic full tag creation. Web-only releases ignore it. The listener accepts the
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
cannot make the API operation atomic. The tag writer checks its pinned policies before each transaction.

## Verification and rollback

The hosted PR release suite exercises both events with synthetic API responses,
real ZIPs and disposable bare Git repositories. The routing tests evaluate the
workflow predicates. Run the Python release and CI suites, Node tests, actionlint and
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
