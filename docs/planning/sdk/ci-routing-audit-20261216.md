# Axiom Actions routing audit, December 16, 2026

Baseline `origin/main` was `2fe21c2d1e6962a3ef90560b82fa6571d342c57d`.
GitHub returned `protected: false` for `main`, HTTP 404 (`Branch not protected`)
for branch protection and required status checks, and empty arrays for both
effective branch rules and repository rulesets (including parents). This
describes the merge rules visible at audit time. It leaves the published SDK's
verification dependencies and the G0 aggregate decision contract in force.

In [PR #175](https://github.com/Mostorm-Labs/axiom/pull/175/checks), the two
Semantic consumer executions both failed the same four native targets, while
both sets of cross-target jobs and the product Web/Windows jobs passed. The PR
merged with failing checks. The standalone protocol seed and the G0 DAG both
passed the protocol vectors. In the next comparison run, the product Web job
took ~18 minutes and Windows ~22 minutes. The Build Environment matrix took
~14.5 minutes from workflow start, including its Intel Mac build/test, and the
G0 DAG waited ~20 minutes for its Apple job before aggregating. These overlaps
cost runner time and can delay a fully settled check rollup. The product
release still waits for its product build and RN artifacts, and the G0
aggregator still waits for its own selected layers. [Product run](https://github.com/Mostorm-Labs/axiom/actions/runs/49584443842)
[Build Environment run](https://github.com/Mostorm-Labs/axiom/actions/runs/49584443474)
[G0 DAG run](https://github.com/Mostorm-Labs/axiom/actions/runs/49584443339)

## Routing changes

| Workflow | Reason and resulting routing |
|---|---|
| `g0-platform-protocol-seed.yml` | Direct PR execution is scoped to its own workflow file. The standalone tool remains available on demand and for the existing `main` push reconciliation. |
| `g0-pr-ci-dag.yml` | Retains `platform/protocol-seed` and the aggregate check. The existing two-boundary protocol seed also checks corpus immutability and whitespace. The schema layer now runs the standalone workspace ownership and determinism validator. The G0 matrix, dependencies and failure propagation stay in place. |
| `build-environment-contract.yml` | The full reusable Semantic v2 matrix now runs here on `main` and manual dispatch. The PR lane still runs native Linux and host tooling contracts and the locked Skia consumer. It leaves stand-alone CI boundary test edits to their CI boundary check. |
| `semantic-sdk-consumer-validation.yml` | Sole PR entry point for the full cross/native Semantic SDK matrix, on SDK infrastructure, dependency authority, workflow and Semantic CMake changes. The reusable release preflight and manual exact-ref validation remain in place. G1 Semantic Codec, G0 conformance and the product SDK checks still select relevant Semantic implementation changes. |
| `semantic-sdk-producer-contract.yml` | Removes the CI boundary test file as an independent trigger. The producer's existing inputs and tests still run on producer and SDK infrastructure changes, including tests of the CI boundary. |
| `g1-04-c-exact-source.yml` | Deletes the one-off C8 push workflow for the removed `codex/gt-g1-04-c8-exact-source-ci` branch. Last execution failed. [Run](https://github.com/Mostorm-Labs/axiom/actions/runs/33569649042) |
| `g1-06-exact-source.yml` | Deletes the one-off A6 push workflow for the removed `codex/gt-g1-06-snapshot-replay` branch. [Run](https://github.com/Mostorm-Labs/axiom/actions/runs/34001120820) |
| `g1-07-exact-source.yml` | Deletes the one-off wire trace push workflow for the removed `codex/gt-g1-07-p36-wire-trace-repair` branch. [Run](https://github.com/Mostorm-Labs/axiom/actions/runs/34316167945) |
| `g1-08-exact-source.yml` | Deletes the one-off R5 push workflow for the removed `codex/gt-g1-08-p36-r5-access-shape` branch. [Run](https://github.com/Mostorm-Labs/axiom/actions/runs/34431449879) |

`git ls-remote --heads origin` returned no refs for those four execution
branches. Repository search found no `workflow_call` callers for those files.
The generator scripts, fixture tests, design plans and frozen gate evidence
still refer to historical workflow identities, and remain available when
auditing previous results. GitHub also lists stale IDs for PR66 materialization
and the temporary getenv and MSVC fixture-decoder runs (last used September 7);
their workflow files were already absent from `main`.

For a PR that changes only an ordinary `runtime/semantic/*.cpp` implementation
file, expect one fewer workflow and nine fewer target jobs (plus preflight and
result). The product, G0 and G1 verification still route as before. For a PR
touching the Semantic SDK lock or `runtime/semantic/CMakeLists.txt`, both
workflow names can still appear, with one full matrix instead of two and the
reusable caller's additional detection job skipped. For ordinary
`verification/**` changes, expect one fewer independent Ubuntu protocol job
with the G0 PR decision still produced. Changes to the standalone protocol
YAML itself still exercise that workflow. These are trigger predictions.
GitHub path-filter limits, additional files in a PR and runner availability
affect real executions and elapsed time. Existing baseline build/compiler
failures in Semantic test lanes still fail the relevant jobs.

## Workflow inventory

Recent runs are GitHub's last top-level run per workflow at the time of the
audit. Older PR/push logs for today's manual-only workflows reflect the
configuration at those revisions. Reusable runs can appear solely under their
callers.

| Workflow | Baseline triggers | Last visible run |
|---|---|---|
| `build-environment-contract.yml` | pull_request, push, workflow_dispatch | [2026-12-15 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/49584443474) |
| `ci-boundary-contract.yml` | pull_request, push, workflow_dispatch | [2026-12-15 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/49584443321) |
| `g0-android-instrumentation-adapter.yml` | pull_request, workflow_dispatch | [2026-09-19 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/35439305494) |
| `g0-apple-xctest-adapter.yml` | pull_request, workflow_dispatch | [2026-09-19 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/35439305490) |
| `g0-full-platform-conformance.yml` | workflow_call, workflow_dispatch | — |
| `g0-nightly.yml` | schedule, workflow_dispatch | [2026-12-15 schedule](https://github.com/Mostorm-Labs/axiom/actions/runs/49653347852) |
| `g0-platform-protocol-seed.yml` | pull_request, push, workflow_dispatch | [2026-12-15 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/49584443579) |
| `g0-pr-ci-dag.yml` | pull_request, workflow_dispatch | [2026-12-15 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/49584443339) |
| `g0-release-conformance.yml` | workflow_dispatch | [2026-08-25 workflow_dispatch](https://github.com/Mostorm-Labs/axiom/actions/runs/32856512494) |
| `g0-windows-native-adapter.yml` | pull_request, workflow_dispatch | [2026-08-25 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/32830263162) |
| `g1-04-c-exact-source.yml` | push | [2026-09-01 push](https://github.com/Mostorm-Labs/axiom/actions/runs/33569649042) |
| `g1-06-exact-source.yml` | push | [2026-09-06 push](https://github.com/Mostorm-Labs/axiom/actions/runs/34001120820) |
| `g1-07-exact-source.yml` | push | [2026-09-09 push](https://github.com/Mostorm-Labs/axiom/actions/runs/34316167945) |
| `g1-08-exact-source.yml` | push | [2026-09-10 push](https://github.com/Mostorm-Labs/axiom/actions/runs/34431449879) |
| `g1-semantic-codec.yml` | pull_request, push, workflow_dispatch | [2026-12-15 push](https://github.com/Mostorm-Labs/axiom/actions/runs/49539905683) |
| `g3-web-reference-host.yml` | workflow_dispatch | [2026-11-02 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/41421958237) |
| `g3-windows-reference-host.yml` | workflow_dispatch | [2026-11-02 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/41421958313) |
| `g4-5-programmable-brush.yml` | workflow_dispatch | [2026-11-01 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/41306973038) |
| `g4-6-c-qualification.yml` | workflow_dispatch | [2026-11-01 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/41306973012) |
| `g4-7-qualification.yml` | workflow_dispatch | [2026-11-01 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/41306973023) |
| `poc02.yml` | workflow_dispatch | [2026-11-01 push](https://github.com/Mostorm-Labs/axiom/actions/runs/41295459688) |
| `poc03.yml` | workflow_dispatch | [2026-11-01 push](https://github.com/Mostorm-Labs/axiom/actions/runs/41314238680) |
| `r1-full-consumer-validation.yml` | workflow_call | — |
| `r1-full-producer-contract.yml` | pull_request | [2026-11-02 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/41421812612) |
| `r1-full-release.yml` | workflow_dispatch | — |
| `rf01.yml` | workflow_dispatch | [2026-11-01 push](https://github.com/Mostorm-Labs/axiom/actions/runs/41314238700) |
| `rn-sdk-release.yml` | workflow_call, workflow_dispatch | [2026-12-15 workflow_dispatch](https://github.com/Mostorm-Labs/axiom/actions/runs/49535525193) |
| `sdk-preview-release.yml` | workflow_dispatch, pull_request, push | [2026-12-15 workflow_dispatch](https://github.com/Mostorm-Labs/axiom/actions/runs/49654735179) |
| `semantic-release-set-contract.yml` | pull_request | [2026-09-08 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/34173931713) |
| `semantic-sdk-consumer-validation.yml` | workflow_call, pull_request, workflow_dispatch | [2026-12-15 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/49533634165) |
| `semantic-sdk-producer-contract.yml` | pull_request | [2026-12-15 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/49584443780) |
| `semantic-sdk-producer.yml` | workflow_call | — |
| `semantic-sdk-release.yml` | workflow_dispatch | [2026-09-07 workflow_dispatch](https://github.com/Mostorm-Labs/axiom/actions/runs/34148815463) |
| `semantic-toolchain-producer.yml` | pull_request, workflow_dispatch | [2026-10-06 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/37421551681) |
| `skia-sdk-r1-full-producer.yml` | workflow_call | [2026-08-21 pull_request](https://github.com/Mostorm-Labs/axiom/actions/runs/32524613315) |

Reusable call edges were audited from local `uses` references. G0 nightly and
manual release conformance call full platform conformance. Stable SDK
publication calls RN release. Semantic release calls its producer and consumer
validation. The Semantic and R1 producer contracts call their own producer
workflows, and the R1 contract also calls consumer validation. R1 release
calls the Skia producer. The Build Environment caller and its Semantic
consumer relationship are covered above. None of these call edges is removed.

Changed workflow files pass actionlint 1.7.11. Whole-tree lint reports a
pre-existing warning at `skia-sdk-r1-full-producer.yml:104` for interpolating
`github.head_ref` in the artifact reuse command. That producer is outside this
routing change, and editing the workflow triggers the full Skia source
production matrix under the current classifier.
