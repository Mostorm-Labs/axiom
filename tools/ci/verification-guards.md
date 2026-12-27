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

## RN hosts

The PR planner reconstructs a patch against both the original and merged
trees. Only an exact removal of the current RN publication accompanied by
otherwise reproducible patch metadata can omit the Apple host contribution
of that metadata. The publication plan itself keeps its normal checks.
An independent spec, bridge, native interface or install input can still
require both hosts. Unknown or policy edits and legacy mode keep the floor.

Run `python3 tools/ci/impact.py --replay`. For a two-parent merge use
`python3 tools/ci/impact.py BASE HEAD MERGE` and compare with
`--mode legacy`. On c99773b (#272), the old floor selects 18 lanes and
17 targets. Enabled replay selects the same lanes and Apple slices with
16 targets, omitting only rn-apple. On 1b516f51 (#273), both select four
lanes with zero targets. An edit of the planner itself must take the
trusted union. These are counterfactual replays, not new Actions timings.
The two host builds took about 1163 seconds in #272, excluding preparation.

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
