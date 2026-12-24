# W7 source-profile layout

`tools/axiom-cli/layout/index.mjs` is a local source module, not an SDK export
or a persisted layout model. Runtime Section is the existing Frame-like
container. Its boundary is **local** to its transform; `queryObjects` exposes
world-space axis-aligned bounds as `[left,top,right,bottom]`, while
`readSection(id).children` is the direct child list. Reparent preserves world
pose, and resizing a Section changes its boundary, not its children's layout.
Scene JSON rejects nested containers and the visible query is not a complete
hierarchy. Use an authoritative Section child list, never `visibleIndex`, to
establish membership. The caller must derive the world interior rectangle from
the Section boundary and its full world transform; a rotated, sheared or
otherwise non-axis-aligned interior is outside this module's layout model.

```js
import {planFlow, planConstraints, applyPlan} from './tools/axiom-cli/layout/index.mjs';
const children = [
  {id:'20000000000000000000000000000000', rect:[3,4,20,10]},
  {id:'30000000000000000000000000000000', rect:[40,4,30,20]},
];
const plan = planFlow({frame:[0,0,100,100], children,
  direction:'horizontal', padding:[5,5,5,5], gap:4,
  align:'start', distribution:'packed'});
// First item: {id, before:[3,4,20,10], after:[5,5,20,10],
//              matrix:[1,0,0,1,2,1]}
// Under exclusive writer control, and using the basis captured with the
// hierarchy and geometry used above:
await applyPlan(controller, {sectionId, basis, plan});
```

Inputs are ordered direct children, identified by unique nonzero 128-bit IDs
as 32 lowercase hex digits. Rectangles use world `[x,y,width,height]`; the
caller supplies the desired interior, so decorations, strokes and title areas
are its responsibility. Padding is `[top,right,bottom,left]`. Flow accepts
horizontal/vertical, cross-axis start/center/end alignment, packed fixed gap
or space-between distribution (with `gap` as minimum). It rejects overflow,
invalid coordinates and duplicate IDs. Empty children are valid. `planConstraints`
pins fixed-size objects to start, center or end on each axis when a frame moves
or resizes; each child may override the `horizontal` and `vertical` defaults
using those same keys. It does not stretch objects or persist reactive constraints.
Outputs are copied before/after rectangles and world translation matrices.
Repeated planning on the result is stable within 1e-7 world units.

`applyPlan` requires one exclusive writer across capture and application. It
checks the complete Runtime basis, the exact direct child set and world bounds
before writing, then uses `transformObjects` with a fresh generation per
object. Commits are independent, not atomic. `LAYOUT_APPLY_INCOMPLETE` carries
the known `receipts`, `failedId` and underlying `cause`; a failed or uncertain
write requires fresh inspection and reconciliation, not automatic replay.
The module does not save files, grant authorization, manage resources or
establish durability. W5's current owner facade does not expose `readSection`,
so this adapter cannot yet apply to a W5 managed document through that facade.
External documents require a non-overwriting copy; in-place save is limited to
the existing W5 exclusive managed owner.

For W8's trusted ScenePatch host, a caller holding the complete authorized root
SceneObject can copy it to `after` and add `matrix[4]` and `matrix[5]` to the
two translation entries of `after.transform`, producing
`{action:'update',before,after}`. The host validates membership, basis and DTO;
this is only for Scene JSON's supported root objects, not nested Sections.

Pure tests: `node --test verification/w7-frame/layout.test.mjs`. The separate
browser test requires a matching build, runs headless Chrome and does not expose
an interactive server: `AXIOM_W7_WEB_SDK="$PWD/out/w7-web-606/sdk/web" node --test
verification/w7-frame/browser.test.mjs`. A skipped test is not Runtime evidence.

Local evidence on 2026-12-24: the combined tests passed 5/5 in headless Chrome
using Web SDK `2.9.0.0`, Runtime revision
`a2404742aac8c41001c6814a820cdb3196340298`, `dirty=false`, and WASM SHA-256
`2eb181d80709e341c4ebf2e3c461949c5dbb854d3fd1764cc2097f74298d4457`.
The real Runtime test made two nested Sections and two direct shapes, checked
world pose on reparent and parent translation, both flow directions, repeat
stability, invalid and stale input, and fixed-size constraints after resize.
It wrote a new AXMB to a private temporary directory, closed the Runtime and
reopened the file, then compared direct membership, object IDs, transforms,
bounds, resource catalog and exported PNG; the catalog in this fixture was empty.
The before/after PNG SHA-256 was
`62e757e2903f36e949ab890a2cd0475c2a3d1ea3c1fe02dcdc0b18881047cb8c`.
The Runtime source was the clean W6 baseline; this work adds source-profile
layout and tests without modifying the Runtime or SDK. This verifies the
temporary AXMB round trip, not W5 managed in-place saving or another platform.
