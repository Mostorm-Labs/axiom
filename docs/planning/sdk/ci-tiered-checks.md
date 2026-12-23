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
graph for each main push, with a final result job. macOS desktop is not an
active required product: macOS-only paths receive the whitespace check, while
shared Apple and iOS paths still select iOS device and simulator SDK builds and
the iPhone/iPad adapter. Generic SDK infrastructure and release contract tests
run on Ubuntu and Windows; their Mac runs and macOS native/Semantic/Skia desktop
consumer targets remain available on explicit dispatch. The iOS SDK builds
already exercise the locked Semantic resolver and offline Store, so PR/main do
not repeat separate iOS Semantic cross-compiles. Platform-neutral iOS/iPadOS
logical profiles run on Ubuntu; the Apple native adapter still uses macOS.
The release workflow and directly dispatched full Semantic/Skia consumer
workflows retain their original macOS targets. `Axiom SDK and demo release` additionally
requires the newest main push regression for the exact source SHA to have
succeeded and runs release conformance and semantic validation before either
tag publication or Web preview publication. Its existing SDK/native build,
packaging, consumer verification and publication permissions remain in place.
Main regression and release conformance fail when selected jobs or decision
evidence are missing or non-passing. A manual main regression does not replace
the required push run. A new release system therefore cannot publish a commit
until its first main-push regression has completed successfully.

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

For trusted main pushes, the [runner routing rules](../../../.github/routing/README.md)
describe the isolated local builds and queue deadlines. The two hosted
controllers alone can cancel their own unassigned sibling runs. Public PRs
always run hosted. G1 provides the Debug Semantic build when selected alongside
the environment contracts. Standalone environment validation retains its build.
The release-set source snapshot runs on failure or explicit dispatch.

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
