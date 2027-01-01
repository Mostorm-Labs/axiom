# Actions workflow inventory and maintenance

Snapshot of [main at 3698a1fdc](https://github.com/Mostorm-Labs/axiom/tree/3698a1fdc/.github/workflows) and GitHub Actions records on 2026-12-31 UTC. Of 69 registered paths, 12 were already absent. This change retires 10 workflows and consolidates 3 others, leaving 44 files. There are 19 direct-only entries, 9 dual-purpose entries and 16 call-only workflows. The 48 remaining reusable calls all resolve. Only G0 hardware preflight declares a reusable interface without an in-repository caller. It still has a manual entry.

GitHub can retain names and runs for deleted workflows. The file count does not predict the visible sidebar count. No history, artifact, tag, environment or runner setting is removed. The main rules API returned deletion and non-fast-forward protections and no required check contexts. Preserve the PR gate and release evidence independently of that snapshot. A search of accessible Mostorm-Labs code and the companion Canvas checkout found no external workflow callers. Private integrations, unindexed refs and manual API clients cannot be ruled out. Update callers of the three old paths before relying on them.

## Operating the combined workflows

* **CI Boundary Contract** defaults to `mode=static` for hosted Python validation. Choose `mode=replay` on the revision under test to fetch full history and a separate trusted main corpus. It runs the replay tests and requires at least 30 plans. No automatic PR replay is added.
* **Hosted Windows workspace tests** retains the union of both PR path lists. Workspace changes select the isolated Windows job. Packet changes select the Linux fixture, Windows encryption and Linux restore chain. Shared paths, mixed changes, incomplete file lists and stale comparisons select both. The selector reads PR metadata only. The jobs use hosted runners, disposable identities and one-day artifacts.
* **SDK registry preflight** defaults to `mode=formal` on protected main. Only the authorized operator can run the live-tip check in `axiom-registry-read` with `AXIOM_NPM_READ_TOKEN`. Leave `version` empty. Only confirmed first publications use `first_publish`. Choose `mode=preview` on main with just `version=X.Y.Z-web.RUN_ID.ATTEMPT` for HTTPS readback with the original repository `AXIOM_NPM_TOKEN`. The preview job has no formal environment. Mixed or missing preview inputs fail without credentials. Preview runs cannot supply formal check evidence.

## Reading the audit

D = manual or API dispatch, C = reusable call, P = push, PR = pull request, S = schedule, R = workflow completion. Triggers are from the baseline. The caller column lists direct reusable callers before and after where they differ. Follow those rows for indirect callers. API and completion dependencies appear in the notes. Counts and latest dates are snapshots of direct workflow runs, not job executions inside callers. Follow the linked GitHub workflow IDs for live history. A zero is not evidence of disuse.

| Workflow stem | Baseline | Runs / latest UTC | Reusable callers | Decision and dependency |
| --- | --- | --- | --- | --- |
| [`build-environment-contract`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/351965537/runs) | C D | 170 / 2026-12-22 | main-regression, pr-gate | **Keep**. Checks SDK infrastructure and invokes Semantic validation. |
| [`ci-boundary-contract`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/343036214/runs) | D | 344 / 2026-12-22 | — | **Keep**. Static trigger contracts and the separate trusted PR replay mode. |
| [`ci-native`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/464521088/runs) | C D | 0 / — | main-regression, pr-apple-check, pr-gate → main-regression, pr-gate | **Keep**. Native installs, ABI evidence and Android JNI. |
| [`ci-sdk`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/464521089/runs) | C | 0 / — | main-regression, pr-gate | **Keep**. Web and Windows SDK consumer builds and receipts. |
| [`ci01-desktop-probe`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/475607878/runs) | D | 6 / 2026-12-31 | — | **Remove**. Retire fixed workspace diagnosis after a successful probe. Keep the hosted shell fixture. |
| [`ci01-handoff-probe`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/475190249/runs) | D | 2 / 2026-12-31 | — | **Remove**. Retire Build 256 diagnosis pinned to the 2.12.5 source. The new workspace has synthetic tests. |
| [`g0-conformance`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/465754912/runs) | S C D | 8 / 2026-12-31 | main-regression, pr-gate, web-only → main-regression, pr-gate | **Keep**. Scheduled conformance and release qualification. |
| [`g0-physical`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/465754914/runs) | C D | 0 / — | — | **Keep**. Explicit hardware preflight, not covered by hosted tests. |
| [`g0-platform-adapters`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/465754916/runs) | C D | 0 / — | main-regression, pr-apple-check, pr-gate → main-regression, pr-gate | **Keep**. Windows WARP, Android emulator and Apple platform validation. |
| [`g1-semantic-codec`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/342641030/runs) | C D | 368 / 2026-12-22 | main-regression, pr-gate, web-formal, web-only → main-regression, pr-gate, web-formal | **Keep**. Semantic codec and regression evidence. |
| [`main-local-mac`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/464981481/runs) | D | 33 / 2026-12-25 | — | **Keep**. Main routing controller dispatches the read-only Apple worker. |
| [`main-local-win`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/464981482/runs) | D | 33 / 2026-12-25 | — | **Keep**. Main routing controller dispatches the Windows verification worker. |
| [`main-regression`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/464521096/runs) | C | 36 / 2026-12-25 | sdk-execute | **Keep**. Full release regression, including native Apple validation. |
| [`p1-windows-native`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/465776756/runs) | C | 32 / 2026-12-26 | pr-gate | **Keep**. Windows SDK compilation and installation checks. |
| [`pr-apple-check`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/466405085/runs) | C | 0 / — | — | **Remove**. Retire orphaned Apple role decision after the no-Mac PR policy. |
| [`pr-apple-controller`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/466174439/runs) | D | 313 / 2026-12-30 | — | **Remove**. Retire dispatch-only controller that requires a workflow_run parent. |
| [`pr-apple-local`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/466405087/runs) | D | 3 / 2026-12-30 | — | **Remove**. Retire bot-only worker whose only dispatcher was the retired controller. |
| [`pr-capacity`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/466476022/runs) | D | 362 / 2026-12-30 | — | **Remove**. Retire dispatch-only retry job that needs a failed workflow_run payload. |
| [`pr-gate`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/464187055/runs) | PR | 617 / 2026-12-31 | — | **Keep**. Classifier, trusted baseline, consumer checks and final pr-gate. |
| [`pr-history-replay`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/474618208/runs) | D | 0 / — | — | **Merge**. Fold into ci-boundary-contract, mode replay. Keep full history and trusted main corpus. |
| [`pr-ios`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/466476023/runs) | C | 0 / — | main-regression | **Keep**. Required by main-regression for device, simulator and adapter evidence. |
| [`pr-mac`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/468725519/runs) | C | 0 / — | — | **Remove**. Retire orphaned hosted bundle. Current PR gate explicitly excludes it. |
| [`r1-full-consumer-validation`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/339785888/runs) | C D | 0 / — | r1-full-producer-contract | **Keep**. Validate locked Skia artifacts and source-free consumption. |
| [`r1-full-producer-contract`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/339761814/runs) | C | 60 / 2026-12-22 | pr-gate | **Keep**. Skia producer selection and PR contract gate. |
| [`r1-full-release`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/339785889/runs) | D | 0 / — | — | **Keep**. Maintainer-controlled Skia supply release. |
| [`release-native-source-auto`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/474618210/runs) | C | 0 / — | rn-execute | **Keep**. Check automatic native source separately from manual dispatch. |
| [`release-recovery`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/474618213/runs) | P D | 2 / 2026-12-31 | — | **Keep**. Full tag delivery, original-batch recovery and notification retries, including Build 265. |
| [`release-source`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/467764272/runs) | C | 0 / — | rn-execute, sdk-execute, sdk-preview-release, web-only → rn-execute, sdk-execute | **Keep**. Validate the manual caller and checked-out revision. |
| [`release-source-auto`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/474618214/runs) | C | 0 / — | sdk-execute | **Keep**. Check automatic SDK source and tag admission. |
| [`rn-execute`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/467764273/runs) | C | 0 / — | rn-sdk-release, sdk-execute | **Keep**. Native packaging and validation queue execution. |
| [`rn-sdk-release`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/404587305/runs) | D | 93 / 2026-12-30 | — | **Keep**. Standalone native entry and queue identity, including sdk_route.py dispatch. |
| [`sdk-candidate-verify`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/475926894/runs) | D | 1 / 2026-12-31 | — | **Keep**. promotion_check.py dispatches archive verification before promotion. |
| [`sdk-delivery-probe`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/476151759/runs) | D | 1 / 2026-12-31 | — | **Remove**. Retire fixed Build 265 diagnosis after successful recovery. Keep reader_265.py. |
| [`sdk-execute`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/467764274/runs) | C | 0 / — | sdk-preview-release | **Keep**. Full SDK qualification, packaging and historical release controls. |
| [`sdk-mosapi`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/470001283/runs) | R D | 26 / 2026-12-31 | — | **Keep**. Post-delivery consumer of SDK and recovery runs, plus manual delivery. |
| [`sdk-preview-release`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/401634694/runs) | D P | 265 / 2026-12-31 | — | **Keep**. Shared Build number and v / web-v candidate entry. Preserve filename and run identity. |
| [`sdk-registry-check`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/467873249/runs) | D | 0 / — | — | **Keep**. Formal version preflight and isolated Web preview readback. |
| [`sdk-route`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/463953393/runs) | C | 0 / — | rn-execute, sdk-execute | **Keep**. Route validation and manage assignment for native and SDK callers. |
| [`semantic-producer-qualification`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/464521102/runs) | D | 0 / — | — | **Keep**. Manual qualification without a supply release. |
| [`semantic-release-set-contract`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/352123992/runs) | C D | 63 / 2026-12-22 | main-regression, pr-gate | **Keep**. Validate Semantic release set contracts. |
| [`semantic-sdk-consumer-validation`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/352419618/runs) | C D | 151 / 2026-12-22 | build-environment-contract, semantic-sdk-release | **Keep**. Validate native and cross-platform Semantic consumers. |
| [`semantic-sdk-producer`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/352470463/runs) | C | 0 / — | semantic-producer-qualification, semantic-sdk-producer-contract, semantic-sdk-release | **Keep**. Build and validate Semantic supply artifacts. |
| [`semantic-sdk-producer-contract`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/352066523/runs) | C | 170 / 2026-12-22 | pr-gate | **Keep**. Select and verify Semantic producers on PRs. |
| [`semantic-sdk-release`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/352470465/runs) | D | 2 / 2026-09-07 | — | **Keep**. Promote Semantic SDK and open the lock update. |
| [`semantic-toolchain-producer`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/342729436/runs) | D | 57 / 2026-12-22 | — | **Keep**. Maintain and publish the Semantic toolchain. |
| [`single-preview`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/473682172/runs) | C | 0 / — | sdk-preview-release → — | **Remove**. Retire the preview bound to the exact protected 2.12.0 merge in PR 310. |
| [`skia-producer-qualification`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/464521108/runs) | D | 0 / — | — | **Keep**. Manual qualification without Skia publication. |
| [`skia-sdk-r1-full-producer`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/339000095/runs) | C | 13 / 2026-08-21 | r1-full-release, skia-producer-qualification | **Keep**. Build the Skia matrix and aggregate supply artifacts. |
| [`tag-admission-shadow`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/474618217/runs) | C | 0 / — | sdk-preview-release | **Keep**. Read-only admission required by the full candidate gate. |
| [`web-delivery`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/475375390/runs) | P | 0 / — | — | **Keep**. Deliver the original Web package on the final web-v tag and notify. |
| [`web-formal`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/475098685/runs) | C | 0 / — | sdk-preview-release | **Keep**. Qualify and seal independent Web candidates. |
| [`web-notification-recovery`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/475210140/runs) | D | 0 / — | — | **Keep**. Retry only the formal Web notification. |
| [`web-only`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/473344471/runs) | C | 0 / — | sdk-preview-release → — | **Remove**. Retire the 2.12.0 branch-only publishing exception tied to PR 306. |
| [`web-preview-registry-readback`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/455949053/runs) | D | 4 / 2026-12-16 | — | **Merge**. Fold into sdk-registry-check, mode preview. Retain the exact-version readback. |
| [`windows-ci01`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/471024506/runs) | D | 28 / 2026-12-29 | — | **Keep**. Keep signed rehearsal, endpoint deployment, inspection and admission maintenance. |
| [`windows-handoff-interop`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/475085246/runs) | PR | 25 / 2026-12-31 | — | **Merge**. Fold into windows-workroot-tests with independent fixture, Windows and Linux jobs. |
| [`windows-workroot-tests`](https://api.github.com/repos/Mostorm-Labs/axiom/actions/workflows/475215386/runs) | PR | 31 / 2026-12-31 | — | **Keep**. Hosted workspace isolation and synthetic packet interoperability. |

## Already absent from main

These records describe historical runs only. There is no current file to delete.

| Workflow stem | Direct runs | Latest event and date (UTC) |
| --- | --- | --- |
| `axiom-transfer-check` | 1 | push 2026-12-22 |
| `ci01-handoff-hosted-tests` | 2 | pull_request 2026-12-31 |
| `codec-binary-seed-v1` | 3 | pull_request 2026-08-25 |
| `conformance-seed-v1` | 44 | pull_request 2026-08-25 |
| `mac-rehearsal` | 10 | pull_request 2026-12-29 |
| `macos-build` | 12 | pull_request 2026-08-11 |
| `materialize-fixture-decoder-msvc-exceptions` | 2 | push 2026-09-07 |
| `pr66-green-self-edit` | 1 | push 2026-09-07 |
| `runner-proof` | 16 | push 2026-12-22 |
| `schema-v1` | 6 | pull_request 2026-08-25 |
| `tmp-task14-getenv-materialize` | 3 | push 2026-09-07 |
| `windows-build` | 47 | pull_request 2026-08-11 |

## Compatibility and remaining risk

* [The no-Mac PR change](https://github.com/Mostorm-Labs/axiom/commit/5526fda39) removed the two Apple callers and both completion triggers. Neither controller could receive its required parent via dispatch. The local worker required bot admission. Reinstating that policy would require restoring the controller, worker and receipt validation together. Ordinary PRs keep the logical Apple contract. The main regression still calls the iOS bundle. Frozen replay policy and historical test identities remain intact.
* The protected 2.12.0 exception cannot authorize today's main. Historical wrappers referring to the retired files at `@main` cannot replay their old jobs. Do not rebuild old runs. Use [tag promotion and recovery](planning/sdk/tag-release-migration.md) for current full and Web delivery. The Build 265 reader still pins the original product checkout for resume, publication notice and notification-only recovery.
* No further whole-file deletion was established. The signed CI-01 workflow also performs endpoint maintenance. Registry checks, physical preflight, independent supply qualification and notification repair have no equivalent in normal PR checks. Removing just the reusable declaration on hardware preflight would not remove a sidebar entry and could break external clients.
