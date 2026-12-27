# CI verification guards

## Admission

Run `python3 -m unittest tools.ci.test_release_entry` from a Git checkout.
The PR classifier and formal regression admission run this before their
dependent builds. The test extracts only the read-only Python verifier block
from the Apple adapter step. It checks the argument binding, limits execution
to the expected tree lookup and verifier call, uses a temporary receipt folder
and clears the inherited environment. It exercises the current verifier with
valid and stale receipts, the missing tree from Build 243, a positional swap
and a disconnected call. Keep the separate PR gate AST test. Neither fixture
performs delivery or substitutes for the real Apple producer.

## Local Demo and migration

The production entry in impact.py computes the non-RN selection before
applying the immutable base floor. Historical graph tests retain the prior
obligations separately. No dispatch flag can opt into the old selection.
Only a trusted old floor can add the legacy RN host jobs. The candidate
keeps the real executors and evidence checks for that transition. The queue
filenames rn-sdk-release.yml and rn-execute.yml remain in the runner allowlist.
They serve native SDK builds and nonpublishing validation.

Use `python3 -m unittest tools.release.tests.local_native_package tools.release.tests.local_demo_hosts`
for local package and vendor checks. The four private Demo adapters consume
same-source installs. Follow [Demo preparation](../../demos/react-native/README.md).
A remote lock entry, wrong ABI, stale digest or different revision must fail.
The shared Web, SDK, CLI, MCP, G0, Protocol and native Windows obligations stay.
Replay #272 selects 16 lanes and 14 tasks. Android host metadata no longer
contributes a JNI task. Product JNI still runs for actual native inputs.
Replay #273 selects four lanes and no tasks. These are plan counts only.

## Linux and native producers

The Linux G1 job builds with the relocated SDK consumer flags, pinned CMake
and Ninja, Debug and the locked Store. It checks the offline second read,
descriptor, differential fixtures, complete JUnit set and observer process
forms. The same build runs the per-process observer cases too. Only its
successful output on the same run, attempt and SHA can remove Linux from
the secondary matrix. A missing or stale proof preserves the full matrix.
Independent Windows, cross and optional Mac builds remain. Waiting for the
proof may delay other consumers. Build minutes saved do not predict wall time.
The infrastructure matrix owns build_environment and semantic_lock once per
OS. The separate Ubuntu resolver still exercises the actual dependency setup.

The native producer overlaps two subprocess groups on one Mac. Each uses
three compiler slots, a separate temporary HOME, Store and Skia cache,
target-specific build and install directories and an environment allowlist.
Both consume the staged mirror. The parent checks the clean revision and
tree across the join and validates all five native installs before sealing.
The four native archives retain one receipt and one cleanup owner. A failed
branch prevents packaging. Retry compilation with a fresh Build. Publication
recovery uses only previously verified bytes. The obsolete six-member Build
241 repair cannot authorize a new write. Historical tags and archives stay.
Revert the producer or planner changes together with their receipt consumers
on a reviewed branch if a platform fails. Keep publication blocked during rollback.

## Registry pin handoff

The environment for the reviewed version is `axiom-release-21011` on c0b5d08e.
Use the environment selected by the actual reviewed controller for a future
version. A repository variable lookup cannot establish this value. The three
inputs, in order, are `tools/release/registry_receipt.py`,
`tools/release/registry_preflight.py`, `tools/release/registry_reader.cjs`.
Hash each raw file with SHA-256, concatenate the three 32-byte digests in
that order and SHA-256 the result. In a clean reviewed checkout compare
`python3 -m tools.release.registry_receipt --pin` against the following.

```sh
set -eo pipefail
for p in tools/release/registry_receipt.py tools/release/registry_preflight.py tools/release/registry_reader.cjs
do
  openssl dgst -sha256 -binary "$p"
done | shasum -a 256
```

The c0b5d08e source digest is `7c74d41350b2f49d65f6075c50594f556e7c3d9d26f2bcb1bee422b8e1848b38`.
The reviewed candidate must independently reproduce
`d48a0d92f4eefa6ad2c70ac01cf8fa750312b7264484f23f13bc73cdaf176d8a`.
These are offline calculations only. The release owner verifies the merged
tree and no active release, records the existing environment value and
updates AXIOM_REGISTRY_TOOL_SHA256 before creating a new signed receipt.
Stop if either computation differs. Never extend trust to both values.
Roll back only after reverting the code and recomputing the prior digest.
Do not reuse any earlier approval, package or Build for new compilation.

## Windows and CTest

The Windows adapter produces a job output only after its complete CTest
report passes. The PR platform contract consumes it only from a successful
adapter in the same run. The two parent configurations use the same options.
The boundary script itself still configures both fresh graphs. Compare
checkout commit and tree, run and attempt, image, architecture, compiler
and Ninja bytes, CMake version, flags, build switches and tool environment.
Missing or different evidence runs the boundary locally. WARP, trace and all
other tests remain local. A producer failure remains a gate failure.
Mac never consumes the Windows result. Passing an empty boundary value
restores independent execution. The extra dependency can delay G0 startup.
The duplicate in #272 cost about 3.6 Windows machine minutes, with no
guaranteed reduction in wall time.

Compare CTest discovery and JUnit names and status, including required
members and minimum sizes for each selected suite. The 856-case semantic
inventory includes the four observers run separately by G1. The unrelated
PR budget exclusion remains explicit. Changes to reviewed suite floors need
corresponding coverage evidence. Windows desktop tests with conditional
skip code 77 are outside these mandatory sets.

## Release assertions

The 139 standard-assert drivers reviewed at 1b516f51 divide into 108 direct
CMake targets with Unix assertion options, seven Windows host drivers with
MSVC /UNDEBUG, nine CLI and two legacy drivers with loop-applied options,
two other legacy targets with explicit options, seven translation units
that undefine NDEBUG and four direct compiler invocations (three Live
Windows tests and the FC01 source-loss probe). The Windows-surface legacy
driver previously lacked an override. Review generated compile commands
when changing these declarations. Only test drivers should receive the
override. Keep SK_RELEASE and production compile settings unchanged.

For a focused check build the G4GestureArbiter and G45BrushLab drivers in
Debug and Release. Inspect the test compiler command for -UNDEBUG after
-DNDEBUG in Release. In disposable copies negate the first claim and the
scenario check and require a nonzero exit in both configurations. Require
an empty CTest filter with --no-tests=error to fail. No GPU or Windows
claim follows from this focused host test.
