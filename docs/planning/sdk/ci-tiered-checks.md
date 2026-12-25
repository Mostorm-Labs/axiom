# Tiered CI routing

`PR checks` runs on every pull request without a GitHub path filter. Its single
`pr-gate` job checks every selected job result and fails for classification
failure, missing results, failures, cancellation, or unexpected skips. The
classifier compares the PR merge base with the exact head using the complete
Git history, counts rename-aware changes against the event count, and uses a
NUL-delimited, rename-disabled diff to route both old and new names. A missing,
empty, malformed or incomplete diff and unknown paths select all lanes.

The lanes form a union: docs, skill, plugin, MCP and standalone protocol
package changes have their own checks; Web, Windows, Android and Apple changes
select their corresponding SDK and adapter checks. Shared Runtime, schema,
common SDK and public Windows headers also select schema, protocol, semantic
replay, C++, Web, Windows, Android and iOS checks. CI and dependency changes select
shared checks and infrastructure contracts. Semantic or Skia producer inputs
add their existing change classifiers and recipe tests in PRs. The heavy
Semantic and Skia producers are available through manual, non-publishing
qualification workflows. Locked published dependencies remain
the normal consumer source. Every Linux job uses hosted Ubuntu.

`Main regression` runs the complete active-product consumer and cross-platform
graph only before formal SDK publication, with a final result job. macOS desktop is not an
active required product: macOS-only paths receive the whitespace check, while
shared Apple and iOS paths still select iOS device and simulator SDK builds and
the iPhone/iPad adapter. Generic SDK infrastructure and release contract tests
run on Ubuntu and Windows; their Mac runs and macOS native/Semantic/Skia desktop
consumer targets remain available on explicit dispatch. The iOS SDK builds
already exercise the locked Semantic resolver and offline Store, so PR/regression do
not repeat separate iOS Semantic cross-compiles. Platform-neutral iOS/iPadOS
logical profiles run on Ubuntu; the Apple native adapter still uses macOS.
The release workflow and directly dispatched full Semantic/Skia consumer
workflows retain their original macOS targets.

The SDK tag push or manual tag dispatch with publish_release and reviewed_sha
calls Main regression once after source, approval and identity checks. No main
push, PR merge, preview, standalone RN or protocol job starts this graph.
The trusted main workflow revision and resolved tag must match the candidate.
Local children dispatch on main and reject drift before checkout. Each checks
the active parent and route. The parent tracks the returned run ID, validates
all lanes and binds success to the release run, attempt, SHA and tag before
owner selection, signing or delivery. PR results never qualify. Web preview
publication keeps release conformance and semantic checks without the full graph.

Keep formal publication serialized. Existing releases block new regression.
Never retry an ambiguous dispatch or rebuild a workflow attempt. A fresh run
for a failed unpublished candidate requires fresh evidence. Drain old releases
before switching workflows. Use a new tag on the updated main tip. To roll back,
revert the controller, children and SDK gate together before another release.

A tag-push workflow is loaded from the tagged revision. A tag on a historical
commit predating this gate therefore runs that historical workflow; repository
release policy or tag controls must prevent such a tag from directly releasing.
This change does not modify those controls.

The workflow never uses `pull_request_target`, never forwards secrets into PR
jobs and requests read-only repository permissions. Existing separate manual
producer/release workflows remain available. Direct PR evidence expires after one day; shared consumer and producer evidence retains 14 days and
full release decisions retain 30 days. Branch protection needs coordination: the
repository administrator must replace legacy required checks with `pr-gate`
after rollout; this change does not modify protection.

PR and main native verification compile the same locked SDK inputs with unqualified
Build 0, but writes only attempt-specific check evidence and no native package
provenance; it cannot be packaged for release. A failed or cancelled PR job can
therefore be retried in the same workflow run, retaining successful jobs only
for that exact run and revision. Manual and release builds retain the
fresh-run guard. Release publication retries must reuse the original verified
artifacts and never recompile them under an existing Build.

For formal SDK regressions, the [runner routing rules](../../../.github/routing/README.md)
describe the isolated local builds and queue deadlines. The two hosted
controllers alone can cancel their own unassigned sibling runs. Public PRs
default to hosted. G1 provides the Debug Semantic build when selected alongside
the environment contracts. Standalone environment validation retains its build.
The release-set source snapshot runs on failure or explicit dispatch.

## Platform checks

Use `g0-conformance.yml` for the PR graph, standalone PROTOCOL diagnostics,
NIGHTLY and RELEASE. The scheduled run starts at 02:17 UTC and compares two
runs. SDK tag push runs one logical pass. Manual RELEASE requires a full main
ancestor SHA. Both RELEASE and the SDK dry run require five fresh HOSTED profiles. G1 remains
independent. `g0-platform-adapters.yml` selects android, apple or windows.
PRs changing only ordinary shared implementation files in the classifier
allowlist can omit the iOS simulator. Apple, build, packaging, dependency and
unknown changes retain both iOS targets when Apple checks are selected.
Main and SDK package verification always build both slices.

The default reviewed SDK verification also calls `g0-physical.yml`. For a
standalone check select that workflow on main and supply the exact reviewed
SHA. It uses windows-ci-02 with an ordinary user logged in to Session 1.
The temporary limited task creates a D3D12 device and checks WebGL2 pixel
readback with a hardware renderer and a disposable profile. It tries system
Chrome first, then system Edge if Chrome is absent. The result names the
browser. Edge cannot qualify Chrome Stable for release. No PR calls
this workflow. Inspect the job notice and task cleanup before accepting the run.
This preflight cannot supply PHYSICAL records. Sustained performance, image
comparison, package binding and mobile device evidence remain separate.
The release gate checks current-commit G0 wiring for Windows, Web, Android,
iPhone and iPad. Windows checks the native reference profile against the seed
contract. The other adapters also produce in-process scenario observations.
Native builds, unit tests, package consumers and integrity checks remain mandatory.
External soak owns physical performance, stability and compatibility. No prior
artifact or connected device fleet is required. A hosted pass never certifies a
device. Inspect the SDK run summary and job log for per-subject results including
missing records and the aggregate decision, even on failure.

## Supply chain entry points

| Purpose | Semantic | Skia |
| --- | --- | --- |
| Locked consumer | `semantic-sdk-consumer-validation.yml` | `r1-full-consumer-validation.yml` |
| PR recipe contracts | `semantic-sdk-producer-contract.yml` | `r1-full-producer-contract.yml` |
| Manual production rehearsal | `semantic-producer-qualification.yml` | `skia-producer-qualification.yml` |
| Manual release from main | `semantic-sdk-release.yml` | `r1-full-release.yml` |

Use the **Supply** groups in Actions. Qualification calls the corresponding
reusable producer with aggregation disabled. The separate Semantic toolchain
producer can publish a prerelease only when explicitly requested. Keep the
release-set contract separate from publication. Normal SDK CI consumes
`semantic-sdk.lock.json` and `r1-full-skia-sdk.lock.json`. A resolution
failure needs investigation of the locks, asset transport or Store.

## Local estimates and existing checks

At main `e58cc5f12d9ce84a4e7479cebc88588f1f174924`, direct classification of
#192 head `843d0bc301458de4d70141e841b883079dd6d992` selected ten lanes and
14 top-level verification jobs; #199 head
`63a48041526acd4c6458c80e201acf762dadf50d` selected twelve lanes and 16
top-level verification jobs. These counts exclude the classifier and gate,
and each reusable workflow or matrix can expand into several hosted jobs;
they are not measurements of actual future Actions jobs or duration. Both
include broad CI/shared-runtime coverage. #192 also selects protocol-package
and Skia-producer classification; #199 selects skill, plugin and MCP checks.

A read-only `gh pr checks` snapshot taken during development returned 88 check
records for #192 (including 18 skipped and 19 queued/in progress) and 67 for
#199 (including 19 skipped and six queued/in progress). Those records include
matrix and reusable jobs and are not directly comparable to the estimates
above. CI workflow edits in both PRs overlap this change, especially the SDK
release, Semantic consumer/producer, build-environment and G0 DAG workflows;
integrate by reconciling the final graphs and revalidating their package checks.

Typical routing estimates: a docs-only change selects docs; Web SDK changes
select Web; public Windows ABI or shared Runtime changes select the shared
cross-platform set; a CI workflow change selects shared checks and the CI and
infrastructure contracts; a macOS desktop-only path selects whitespace, while
iOS changes select device, simulator and adapter checks. Unknown paths
conservatively select every lane.
Actual runner counts, durations and outcomes require a hosted run.

The historical C8 exact-source test now uses its frozen C8 revision instead of
current HEAD. The source-scope and identity assertions remain in force, so
later unrelated main commits do not invalidate that historical fixture.

The MCP check consumes the same run's verified Web ZIP, tests in isolation
and verifies a local MCP tarball without registry credentials. The stable
SDK workflow independently verifies its own MCP tarball before publication.
