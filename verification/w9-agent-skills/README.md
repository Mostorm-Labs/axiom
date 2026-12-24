# W9 independent evidence and integration gate

This is an interim W9 result, not final acceptance. The starting tree was clean
at `a2404742aac8c41001c6814a820cdb3196340298`. The examples call the existing
W6 Native SDK-backed `axiom scene new`, `patch`, `query`, and `render`; they do
not call a W7 layout interface or a W8 executor. The parameter generator emits
only a patch for an empty Scene JSON interchange board. It does not implement a
Runtime, layout engine, project owner or sandbox.

## Local evidence, 2026-12-24

On macOS arm64, Node 22.14.0, a local copy of the W6 acceptance CLI and Native
framework was used. Its Native manifest states SDK `2.9.0.0`, source revision
`a2404742aac8c41001c6814a820cdb3196340298`, dirty `false`, and
`NOT_QUALIFIED`; framework SHA-256 is
`b91f62bda30d28ea77f5cbd2475809b8c60c3825a6d687c74b119959660e5bb0`.
The CLI SHA-256 is
`3b098d9921c57b827674e467fa00d215909fd7893e39a3419f2e25f12208cfaa`.
The Semantic Web SDK also resolved offline from the locked store. No SDK was
installed or changed in another workspace. The locked dependencies were not
rebuilt from source.

`calm Discover Deliver` and `warm Sketch Review` were applied and rendered in
the actual Native Runtime. Both PNGs were visually inspected: two equal boxes,
separate legible labels and a straight bound arrow without visible overlap or
clipping; colors matched their respective palettes. The generated previews in
the local `out/w9-cases` directory have SHA-256
`8677dce95460987b7b21f16fc3c10c2511ad8aac9e4e4311b25a1baa6b82c2e0`
and `4df73e97bec9bdd9e063d6e37d37a2634696e13ed4e511c3bcd165528b5dba1f`.
These hashes identify the initial manual examples, not cross-platform pixel
goldens. Each generated file has five editable Scene JSON objects. Preview alone
does not establish presentation receipts, project durability or general text fit.

The real W6 managed CLI test imported the retained synthetic AXMB fixture with
its explicitly authorized CJK font, added a shape to a W5 managed copy, saved,
reopened, and read back three objects and three resources; stale version refusal
and unchanged external source were checked. The external-file test separately
edits the fixture, saves a new AXMB file, reopens it and checks shape and
resource readback. These tests do not prove the W7/W8 workflow.

## Style examples as AXMB, 2026-12-24

`style-projects.mjs` independently generated both style scenes through the W6
CLI, imported each into a fresh Native Runtime with a fresh basis, and used the
W6 source-profile `captureProjectBundle` plus `authorizeProjectDirectory.create`
to publish distinct, no-replace `.axiom` files. Each was checked for the AXMB
magic and decoded as a v1 bundle, then read from disk and restored through
`openProjectBundle` in a new Native host. Five root objects, their full Scene
JSON readback including shape styles, transforms, connector endpoints, text,
and font ID matched the pre-save Runtime state. The exported PNG bytes matched
before and after reopening. Updating `Discover` to `Explore` and `Sketch` to
`Plan` with a fresh reopened basis succeeded; separate edited AXMB files were
saved, reopened and checked again. The input Scene JSON and the first published
AXMB were checked byte-for-byte unchanged; a second publication to the same
name was rejected. This is a single-writer local test, not an Axis integration
or a test of concurrent external writers.

The five-object scenes reference the built-in Noto Sans Latin font ID
`bd33d3f01e91dea357eb3d95bbcfd0f5`; both the Runtime resource catalog and AXMB
blob lists were empty. The matching Runtime rendered the text, but this does
not prove another Runtime has that embedded font. To exercise a nonempty
resource reference, a second variant of **each same styled document** imported
the synthetic 70-byte red PNG from the W5 tests as an image object. Before
capture, the selected image's resource ID matched the catalog entry; the bundle
contained the exact bytes with SHA-256
`4ff6ab670a58c14270e034e2090d9a432caa263a14e0a25785386b0c12f880b5`.
After reopen the same known image ID remained visible, its catalog identity and
resource bytes matched, and the PNG output matched the pre-save preview. The
shape, text and connector were also read individually and matched, and a text
edit after reopen succeeded. These are known objects in a flat disposable
document; the visible query is not used as a complete hierarchy. Scene JSON
export rejects the image-containing document, so no partial export was used.
The source-profile selected-image API did not provide a direct image-to-resource
read after reopening without selection; the recorded pre-save reference plus
post-reopen image, bytes and rendering are the evidence available here.

The local run's `out/w9-projects-run2` contains the source scenes, AXMB files,
reopened and edited PNGs, and `evidence.json` with actual object/resource IDs and
hashes. The two reopened resource previews were visually inspected: the two
colored nodes, labels and arrow remain legible without overlap, and the
synthetic red image appears below them. The files contain generated document
timestamps and image IDs, so project hashes differ between runs; PNG hashes are
recorded evidence for this build, not cross-platform goldens.

| Style | Initial AXMB SHA-256 | AXMB with image SHA-256 |
| --- | --- | --- |
| calm | `1b34cd8b2fcdc388b82553cde243275434cf1d52ed84f4d9f9bdea10d4f91048` | `572d16d0a6aef0ec94ffcbccbe81a281e23c0ba5949c4618fad80f8ff4ca6389` |
| warm | `8f7a989eb39d8290b3f1141359aeb392d332ab938cdebe1cd413e184c92c624c` | `ac9ea1762236ca5600b090eb9be1f39178cb2a1ae2ac7f3c8cd3cb74fd4dedef` |

## Reproduce

Use a W6 SDK and CLI built from the same exact revision and an isolated SDK
copy. Build and dependency instructions are in `tools/axiom-cli/README.md` and
`packages/axiom-mcp/headless/README.md`. The executable must be installed beside
its matching framework. Paths below point to that copy, not a shared install.

```sh
export AXIOM_W9_NATIVE_SDK="$PWD/out/w9-tools"
export AXIOM_W9_CLI="$AXIOM_W9_NATIVE_SDK/bin/axiom"
AXIOM_W6_NATIVE_SDK="$AXIOM_W9_NATIVE_SDK" AXIOM_W6_CLI="$AXIOM_W9_CLI" \
  AXIOM_W6_PROJECT_SAMPLE="$PWD/verification/w6-project/fixtures/axis-web.axiom" \
  node --test verification/w6-project/managed-cli.test.mjs
node --test verification/w9-agent-skills/*.test.mjs
node verification/w9-agent-skills/style-projects.mjs out/w9-projects-fresh
```

The last command requires that its output directory not already exist; it
retains the actual `.axiom` files and previews for inspection. It uses the
local matching framework, creates a fresh Runtime per reopen, checks partial
results, and never overwrites an output. For parameter invocation details see
the template README. Automated tests clean up their temporary files. Inspect
previews as well: the checks do not measure text bounds.

## Required follow-up before W9 acceptance

After both W7 and W8 are independently accepted, the coordinator must supply
their exact accepted SHAs and redispatch W9. In an isolated verification
environment, bind those actual interfaces and use representative styles with
changed parameters, exercise their layout and execution, inspect actual PNGs,
save and reopen the resulting editable project with resources, and document
exact calls, commits, visual findings and repeatable steps. Do not merge W7 or
W8 implementation into W9's independent delivery or substitute mocks. Preserve
external save-as and W5 managed ownership rules; `visibleIndex` is only visible
objects, not a full hierarchy. Until that work is done, W9 remains pending.

Coordinator-provided planning information, not yet verified against accepted
commits: W7 expects `tools/axiom-cli/layout/index.mjs` with `planFlow` and
`planConstraints`, returning translations for explicitly supplied direct
children in a common world coordinate system. W8 expects
`packages/axiom-drawing-sandbox/index.mjs` with `runDrawingScript` and a trusted
`layoutAdapter` that returns bounded ScenePatch JSON; the host must establish
membership, full DTOs, authorization and basis. For the eventual integration,
the two known flat nodes and their explicit layout region are suitable; these
examples do not demonstrate nested Frame writes or a persistent layout rule.
