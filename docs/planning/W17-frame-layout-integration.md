# W17 Frame layout: solver candidate and integration requirements

Status: implementation proposal, not semantic authority or a consumer contract.
The shared schema, versions, migration, operation and API contract remain to be
decided by the shared authority work. Group v1 remains unchanged. The internal
solver is not connected to the document, editor, SDK, text service, or rendering.

## Inputs required by this solver

- An ordered tree with a stable document object mapping, including each child's
  placement and order. Resolve component instances before constructing the tree;
  this solver does not own instance identity, overrides or references.
- For each axis, a sizing mode (fixed size, hug content, or fill parent); a
  fixed size supplies a finite nonnegative scalar. Containers also require an
  axis, four finite nonnegative padding values, a finite nonnegative gap, and
  start/center/end alignment on each axis. The schema authority must decide the
  actual supported range, precision, defaults, presence and versioning; these
  candidate values are not allocated wire fields or enum numbers.
- A text/leaf measurement callback taking an object key and an optional resolved
  width, returning finite nonnegative natural width and height. A text owner
  must measure wrapped text at the supplied width using resolved font resources,
  and explicitly fail if it cannot provide the measurement. Font substitution,
  resource readiness, text version, and measurement identity need to participate
  in invalidation. Reference and variable resolution (including W19 spacing and
  fonts) remains with its respective owner; the solver consumes resolved values.
- Outputs are parent-local rectangles in input order. The caller associates
  these with object identities; they do not themselves modify canonical state.

## Candidate calculation behavior

Measure non-fill children first, then divide remaining main-axis space equally
among fill children. A fill cross-axis child receives the available cross size;
a fixed child uses its fixed size and a hug child is measured intrinsically. Hug containers enclose their
children, padding and gaps. Fill depending on a hug dimension has no resolved
extent and is rejected instead of iterating or guessing. Empty containers hug
their padding. When content exceeds the fixed inner size, fill receives zero and
start/center/end alignment applies to the negative remainder; overflow is not
clipped or silently shrunk. Padding larger than the container leaves zero inner
space. Calculation has node and depth limits and returns no partial tree on
invalid numeric input, unresolved fill, missing or invalid measurement, or limit
failure. These choices require product and authority review before publication.

On a change to constraints, child order, hierarchy, intrinsic geometry, text,
font resources, or available container size, reconstruct the affected tree and
remeasure dependent ancestors and descendants. Text wrapping can change an
ancestor's hug height and reposition siblings. The pure solver intentionally
does a full solve and caches no measurements. The eventual Runtime integration
must preserve W16 preview, batch, authorization and undo semantics and decide
how one coherent intent relates derived layout to canonical operations, remote
updates, persistence and recovery. Do not mutate the scene as an alternative
document owner or treat presentation as commit.

## Required integration evidence

The local solver tests exercise nested layouts, width-dependent fixture
measurements, content/size changes, alignment, fill, overflow, bad values and
budgets. The fixture is not the actual text implementation or browser evidence.
The isolated type comparison can be run with
`python3 runtime/interaction/tests/run_frame_layout_mapping_test.py`; add
`--sanitize` with a sanitizer-capable compiler for ASan/UBSan. It extracts the
header from pinned local Git object `0365f25e814cf7d9e8534f54540f83dc66cb338b`
into a temporary worktree directory and removes it after the run. Its test-only
mapping is not a production adapter or evidence of semantic storage or commit.
The text adapter marks RichText leaves for measurement even when both axes are
fixed, so a zero-width text leaf or unavailable font fails the complete solve;
unmarked non-text leaves can retain legal zero dimensions. The adapter uses the
existing text service and rejects unsupported natural probes and unavailable or
substituted fonts. This is not yet connected to a document or consumer.
The adapter uses a private measurement pass so it does not replace the painted
text geometry used by the editor. Natural measurement currently probes at 4096
units and rejects wrapped or non-left-aligned text rather than guessing an
intrinsic width. `W17FrameLayoutText` exercises the locked Skia text stack and
Roboto font, including reflow, missing resources and presentation substitution;
it is not a document, Web, persistence or cross-platform integration test.

The `axiom_frame_layout_cross_test` target runs the same production solver and
text service fixture on native and Web/WASM. Build it in each platform's
headless-Skia CMake configuration, then invoke
`node runtime/interaction/tests/frame_layout_cross_browser.mjs <native-executable> <web-target-directory> <chrome-executable> <isolated-chrome-profile>`.
The runner launches real Chrome, compares all emitted rectangles within
1/1024 document unit and requires identical line counts and zero-width failure.
It also independently asserts padding, fill, gap and alignment in the shared
fixture. This compares derived solver behavior, not document persistence or
the public SDK; the browser profile must be disposable and outside shared caches.
The candidate supports optional per-axis parent constraints that override a
nested node's own size only in the derived solve; the authored value is not
changed. It limits an expanded tree to 4096 nodes including the root and leaves
and 32 edges from the root. Shared-contract review is still needed before these
choices become document semantics. Inputs and calculated sizes and positions
outside a magnitude of 1000000 fail the derived solve.
After authority and integration, verify actual text service measurements and
reflow with the same font resources in native and Web SDK consumers, compare
positions and sizes under a documented tolerance, and exercise invalid and
unavailable measurements. Verify old documents and explicit migration,
save/reopen, W16 batch/preview/authorization/undo, nested instances and
resolved variable changes. Include checks that W20 can consume the eventual
supported capability through its proper Runtime/SDK boundary. No such end-to-end
behavior is asserted by this candidate.
