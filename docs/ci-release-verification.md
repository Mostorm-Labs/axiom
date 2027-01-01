# CI selection and protected SDK verification

This describes the proposed workflow changes relative to merged PR #252.
The version, release plan, protected refs, credentials and publication of
that release remain under its original owner.

## PR decisions

`tools/ci/classify.py` walks the merge-base diff including deletions and both
sides of renames. It checks completeness against the event count and emits
per-file reasons. Unknown paths select Web, while known files retain their existing lanes. An incomplete diff uses Web plus the known paths that can still be enumerated; a missing commit or unverifiable merge identity remains an error. Shared Runtime and SDK inputs select their consumers.
For a same-repository SDK bump into `main`, the PR planner checks that the
source Build is zero, the version increases and every change can be reconstructed
in both the submitted and merged trees. Only then does it replace the normal
consumer plan with static `identity` verification and `pr-gate`. This path runs
no Web or native compilation, package suites or consumer builds. Metadata edits
reuse a matching completed gate or run the same selection again. The event-free
classifier keeps its conservative Web baseline. Mixed changes retain their
ordinary checks. Historical Web evidence remains valid for its original run.
Apple changes run the Linux logical Apple contract. Manual verification and
protected release Apple builds remain available.
The gate rejects failed or cancelled dependencies, skipped required checks,
and missing, stale or mismatched receipts. PR outputs cannot enter a release.

| Input | Required work |
| --- | --- |
| Web Demo server or process tests | Linux Web package, browser and external consumers, installed Web startup and HTTP responses on hosted Ubuntu |
| Web SDK | Web package, consumers, plugin and MCP integration |
| Native Headless service or ownership tests | Web SDK checks; native Headless execution is outside PR automation |
| MCP implementation | MCP against the same-run Web SDK. Live transport and wire inputs additionally exercise RNW |
| Platform code | Owning platform, relevant RN adapter and platform checks. Windows DLL plus RNW uses one graph with two components |
| Documentation | Documentation and whitespace checks |
| Exact SDK version PR | Static version, declaration, lock and registry-coordinate validation on Linux, plus the matching reviewed changelist in both submitted and merged trees |
| Workflow or routing code | Workflow lint and boundary tests, plus release tests or affected consumers as applicable |

Replay using the repository root and both commit objects.

```sh
python3 tools/ci/classify.py aafae1519 4e0ade350 9
python3 tools/ci/classify.py 4e0ade350 bc17ad0a8 36
python3 tools/ci/classify.py aafae1519 bc17ad0a8 44
```

The baseline counts use the classifier from `aafae1519`. They count selected
lanes, excluding the planner, final gate and the previous separate P1 event.
The new lists include P1 as `rnw` whenever it is required.

| Replayed diff | Previous lanes | Previous P1 | New selection |
| --- | ---: | --- | --- |
| Web fix | 9 | No | ci, docs, web, web_server |
| Version preparation | 16 | Yes | ci, docs, identity, release |
| Combined | 17 | Yes | ci, docs, identity, release, web, web_server |

The #239 shortcut required the complete SDK and MCP set and allowed only
three README additions. New host locks, the plan and release changes
invalidated the whole shortcut. The old P1 glob also matched host locks
independently. The replay now reproduces 27 metadata files. Host locks only
move the common and platform package versions and their internal dependency.
Even a third-party package with the same old version keeps its exact bytes.
Integrity, registry URLs, runtime code, flags, type or ABI changes trigger
the underlying checks. Release workflows and key mappings retain the
workflow and release contracts. The additive server check is recognized
only if removing its exact commands and step dependency restores the base
workflow and validator. No PR title or filename suffix grants this shortcut.

## Protected execution and evidence

1. Keep the existing signed approval, tested merge, unique protected push,
   actor, tag and main-tip checks. The common gate runs NIGHTLY, Semantic,
   infrastructure, Windows WARP and Linux KVM Android adapter checks.
   Its `common:` receipt cannot authorize a write.
2. The protected run launches RELEASE G0, Protocol, Web, Windows and native
   production. Each uses a clean checkout and the shared positive Build.
   Linux handles logical G0, Protocol and Web. Windows 2025 x64 runs MSVC
   14.51, the 34 SDK tests, installed and ZIP consumers, and optional RNW.
   The two Windows DLLs have different exports. CMake installs them in
   separate roots from the same Ninja build. Each final archive retains its
   own digest, signing decision and consumer checks.
3. One hosted macOS 15 ARM64 job builds iOS, simulator, macOS and the two
   existing Android cross targets. It verifies the packed Mac framework
   signature and C consumer, seals the packages, then runs Mac G1 and the
   logical Apple adapter in a second checkout. The job has no publisher
   credentials or decryption identity. Device and simulator, both Android
   manifests, the Apple reference and successful G1 are mandatory. The
   Android emulator continues on Linux KVM. Physical checks stay separate.
4. The handoff checks producer and regression receipts against the signed
   scope. It rejects other attempts, revisions, Builds, toolchains,
   architectures, configurations, missing uploads and different Windows
   graphs. A separate Ubuntu verifier checks sealed bytes and produces
   manifests. Each original producer and the verifier clean their own files
   under `always()` and emit proof after checking removal. A small Linux
   job verifies these receipts. A hard termination may prevent cleanup
   evidence and then blocks publication.
5. After verification and cleanup, an isolated publisher rechecks main, tag,
   Protocol and every selected coordinate. Web writes first with `latest`.
   The next publisher checks the exact same Web receipt, installation and
   remote integrity before creating the GitHub draft. The remaining writers
   require that success. Notification requires successful selected jobs and
   explicit skips for unselected jobs. Ambiguous writes stop the run.

| SDK plan | Private packages | Sealed files including Protocol, nine ZIPs and two manifests |
| --- | ---: | ---: |
| Default | 2 | 12 |
| Five RN packages | 7 | 17 |
| MCP only in addition to Web and Protocol | 3 | 13 |
| RN and MCP including the reviewed legacy plans | 8 | 18 |

The independently versioned MCP package contains the tested distribution.
There is no separate native Headless release archive. Source, CLI, direct
MCP packaging, independent RN entry points, rendering and browser tests
remain available. The explicit MCP switch controls registry lookup, signed
coordinates, testing and packing for release, transfer, publication and
notification. The Windows signing exception remains version-specific.
Without an approved exception, an unqualified signer must fail closed.

## Allocation and compilation comparison

[Build 238](https://github.com/Mostorm-Labs/axiom/actions/runs/51890678920)
failed at Web. Jobs API timestamps show six assigned Macs. Skipped jobs are
excluded. Wait is creation to start, duration is start to completion.

| Job | Wait in seconds | Duration in seconds |
| --- | ---: | ---: |
| Hosted iOS verification | 608 | 746 |
| Web | 305 | 117 |
| Protocol | 306 | 112 |
| RELEASE G0 | 304 | 30 |
| Mac G1 | 605 | 570 |
| Cleanup | 608 | 5 |

Waits overlapped. The observed span from iOS creation to cleanup completion
was 52 minutes 49 seconds. The final 613 seconds were solely the cleanup
allocation and check. The previous successful eight-package path would
request 15 Mac jobs. Five cover iOS, Web, Protocol, G0 and G1. Another
five cover Web first, native Apple, handoff, verification and cleanup.
GitHub publication, RN, MCP, Protocol and notification account for the
remaining five. The revised protected graph requests one. Both successful
path totals are projections from the workflows.

| Protected compilation | Previous graphs | Revised graphs |
| --- | ---: | ---: |
| Web | 2 | 1 |
| Windows SDK and selected RNW | 3 | 1 with two targets |
| iOS device and simulator | 4 | 2 |
| Android arm64 and x86_64 | 4 | 2 |
| macOS arm64 | 1 | 1 |

With RN selected this projects 14 SDK graphs down to 7. With RN off the
previous count is 13. Demo and RN packaging consume the matching installs.
Separate Debug Semantic, Protocol fixture, reference and adapter checks
retain different configurations. The new critical path is common regression,
then the slowest parallel producer branch including the serial Mac work,
handoff, verification and cleanup, then Web readback and remaining
publication. Hosted queue delays, cross-platform execution, signing and
end-to-end elapsed time still require an authorized release.

## Verification and rollback

Run the three replays, actionlint, the routing and release Node suites,
Python discovery in `tools/ci` and `tools/release/tests`, and the CI boundary
and retention tests. Use disposable test keys for the offline age exchange.
Review the changed registry tool digest for a future authorized candidate.
Keep the current release's pins and plans intact. To roll back, revert this
PR on main through review before preparing a new candidate. Preserve any
existing tags, public packages and evidence. Never rebuild a prior run.
