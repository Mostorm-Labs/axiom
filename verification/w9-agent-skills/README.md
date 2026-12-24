# W9 independent evidence and integration gate

The W9 independent starting tree was clean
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

## W6 / W7 / W8 integration, 2026-12-24

The integration ran using W6 `a2404742aac8c41001c6814a820cdb3196340298`,
W7 `03443fd8374dbd7d13f8338ef21f34727f5a3611`, W8
`4ac2f08927f8a7575d2894530bd4493de70cc1d2`, and W9 on top of
`46470436b52b1faaa5be007f8aa60598e269595f`. W7 and W8 were extracted to
untracked isolated directories; the harness compares each imported module
byte-for-byte with its exact Git commit before serving it. No W7/W8 source is
included in W9's commit. A fresh local Web SDK was built from an isolated clean
W6 checkout using locked Semantic SDK, prebuilt locked Skia and Emscripten
6.0.6. Its actual `readBuildInfo()` reported `2.9.0.0`, the W6 revision above
and `dirty:false`; the WASM SHA-256 was
`4160c7829c06b3fb2764dbd05b70a1173a3fe94115c7bbad1743124d0165f93a`.
The real test used headless Chrome 159.0.8154.113 on macOS arm64.

For each palette the host registered one explicitly authorized W1 target and
passed the five W9 template changes as JSON parameters to W8's actual
`runDrawingScript` with W8's `exampleScript`. W8 returned five applied
receipts, a complete readback and preview; its `translationExample` then
applied four shape/text updates and the program checked full object readback.
Using that authorized read, the trusted host explicitly chose two root shapes
in a **virtual** region `[40,5,500,250]`, with no inferred hierarchy. It passed
their world rectangles to actual `planFlow` via W8's `createFlowAdapter`; each
returned `[1,0,0,1,20,15]`. The W8 layout instruction applied two shape
translations with fresh basis and returned applied receipts. The host then
used a separate W8 batch to translate the two independent text roots by the
same delta; this and the shape layout are separate, non-atomic commits. The
test checks all other object properties and bound connector DTOs remain
unchanged, and records the request, plan, grants and actual operation receipts.

W8's actual screenshot and fixed-bounds Runtime exports were retained; both
palettes and the before/after images were visually inspected, with readable
labels and no visible clipping or overlap. The host captured each complete W6
Snapshot into an AXMB bundle, published a no-replace file in an authorized
temporary directory, reopened the on-disk file in a fresh Web Runtime, compared
all five objects, resources and preview bytes, and successfully changed a text
object afterwards. The style scenes use the Runtime's embedded Latin font and
had no manifest resource blobs; nonempty image resources are independently
verified in the Native AXMB section above. `out/w9-threeway-run2/evidence.json`
contains the actual plan, operation IDs and artifact hashes; project hashes
change with capture time and are not goldens. Fixed-bounds post-layout PNG
SHA-256 values were `4a8d20e3916c53a6163f146d84def73e917b5f6e04dd574fb73a121a7ea8203d`
for calm and `94f26238987192f8e3f4eea45947668350f226fc6bc430e9567a229555f1014f`
for warm.

The test uses the Scene JSON root subset and a trusted, explicitly supplied
region and members; it neither reconstructs a hierarchy from `visibleIndex` nor
tests nested Frame writes or persistent layout constraints. The W7 nested work
was separately verified by its owner. The host adapter is trusted and is not
an OS sandbox. A Runtime receipt, preview and a local copy are distinct from
Axis durability or cloud acknowledgement; managed in-place saving still needs
the exclusive W5 owner. Windows native hardware was not tested.

### Reproduce three-way integration

Starting in a clean W9 checkout, extract the exact accepted modules into fresh,
untracked directories. Supply a matching W6 Web SDK build as shown below; if
already built, skip the build steps and point `AXIOM_W9_WEB_SDK` at that build.
Never reuse an SDK directory from a different revision or alter a shared SDK.

```sh
mkdir out/w9-w7-isolated out/w9-w8-isolated
git archive 03443fd8374dbd7d13f8338ef21f34727f5a3611 tools/axiom-cli/layout | tar -x -C out/w9-w7-isolated
git archive 4ac2f08927f8a7575d2894530bd4493de70cc1d2 packages/axiom-drawing-sandbox | tar -x -C out/w9-w8-isolated
python3 tools/setup_build_environment.py --core --semantic --target web-wasm32 --facts-output out/w9-web-facts.json --status
python3 tools/setup_build_environment.py --semantic --target web-wasm32 --offline --status
python3 tools/bootstrap_deps.py --web
python3 tools/skia/fetch.py --profile tools/skia/profiles/r1-full-v1.json --lock r1-full-skia-sdk.lock.json --target web-wasm-webgl2 --variant release
git clone --no-hardlinks --no-checkout . out/w9-w6-source
git -C out/w9-w6-source checkout --detach a2404742aac8c41001c6814a820cdb3196340298
ln -s ../../.deps out/w9-w6-source/.deps
python3 out/w9-w6-source/plugins/axiom-orca/probe/build-web.py --facts out/w9-web-facts.json --skia .deps/skia-sdk/web-wasm-webgl2/release --emsdk .deps/emsdk --build out/w9-w6-web
export AXIOM_W9_WEB_SDK="$PWD/out/w9-w6-web/sdk/web"
export AXIOM_W9_W7_DIR="$PWD/out/w9-w7-isolated/tools/axiom-cli/layout"
export AXIOM_W9_W8_DIR="$PWD/out/w9-w8-isolated/packages/axiom-drawing-sandbox"
node verification/w9-agent-skills/web-sandbox.mjs out/w9-threeway-fresh
```

The output directory must not exist. The program serves its test page only on
loopback and runs headless Chrome; it retains PNGs, AXMB copies and evidence for
inspection. Set `AXIOM_W9_CHROME` if Chrome is elsewhere. Any partial or
unknown write stops the run and is not replayed. This is the W9 representative
integration result; the separately authorized item 107 integration Worker must
still run unified verification before the formal PR and merge.
