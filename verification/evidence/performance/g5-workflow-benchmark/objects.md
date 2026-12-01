# Mixed-board object interaction benchmark

The runner opens the public Web SDK in Chromium with a canvas-only host. It restores the hashed snapshot and publishes the fixture font and PNG through the SDK. Every board has the same isolated drag targets and rectangle selection. The remaining objects mix shapes, images, rich text, tables, connectors, solid ink, chalk and wax. Load outside the viewport grows on the 10,000-object board. See each fixture’s `composition` and layout for the distribution.

Each run selects the target before pressing. The single-object cases move a shape, image, table, rich text object and free connector. Shift-click selects the shape and image for a two-object drag. Rectangle selection and the subsequent 48-object drag each acquire the same known set of IDs. Each completed movement is undone before the next case. Each repetition opens a fresh document and browser context.

The host sends ten trusted pointer moves at 25 ms intervals through Chrome DevTools Protocol, then releases at 275 ms. Move and release requests are scheduled independently of acknowledgement. The report records both the sent timeline and the events Chrome delivered, including coalescing. The run verifies the document object count, camera, selected root IDs and all four final bounds deltas. The displacement check allows 12 world units for snapping. Rectangle selection verifies all 48 IDs and the original semantic generation.

| Metric | Meaning |
| --- | --- |
| `firstMoveToImageMs` | Time from the first delivered move to a changed compositor sample. The sample contains both canvas content and selection outlines. |
| `imageChangesBeforeUp` | Number of optical changes between the first delivered move and release. Each change requires at least four pixels differing from the previous sample by more than 12 in an RGB channel at up to 336 × 240 pixels. |
| `longestImageHoldDuringDragMs` | Longest interval between sampled image changes during the delivered drag, including the intervals at its start and end. |
| `maxRafGapMs` | Longest interval between rAF callbacks overlapping the delivered down-to-up interval. |
| `upToNextRafMs` | Time until the first rAF callback following the delivered release. |
| `upDeliveryDelayMs` | Time from sending release on the host to delivery in the page, measured against their Unix wall clocks. |
| `upToObservedResultMs` | Upper bound to observation of the expected selection or new presented document generation. Observation starts after input acknowledgement and polls at 80 ms. |

PNG decoding and pixel comparisons run after measurement. Physical display scan-out is outside the measurement. A run with `OBJECT_CAPTURE=0` measures input and rAF without screencasting. The aggregate evidence retains gesture timing and reduced frame samples.

## Run

From the repository root, set `SDK_URL` to the HTTPS root containing the matching JS/WASM build and `AXIOM_EXPECTED_REVISION` to its full clean revision. Install the repository's Playwright dependency under `verification`. `PLAYWRIGHT_ENTRY` can point at an existing Playwright ES module and `CHROME_EXECUTABLE` can select an installed Chromium binary.

```sh
suite=verification/evidence/performance/g5-workflow-benchmark
mkdir -p out/g5-workflow
OBJECT_REPEATS=2 OBJECT_DPR=2 node "$suite/objects.mjs" "$SDK_URL" \
  out/g5-workflow/objects.json "$suite/fixtures/mixed-100" \
  "$suite/fixtures/mixed-1000" "$suite/fixtures/mixed-10000"
```

Use `OBJECT_CASES=shape,image,table,text,connector,multi,marquee,bulk` to select cases. The output records invalid gestures and the process exits nonzero if a check fails. Following an invalid gesture, the runner restores the pinned fixture before the next case. Only successful geometry-checked rows support timing comparisons.
