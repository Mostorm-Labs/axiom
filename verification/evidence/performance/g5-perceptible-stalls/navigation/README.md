# First visible motion on a restored mixed board

On this 42-object document, the first zoom-out after restoring the saved view held the old board image for **325–351 ms**. Six wheel events changed the requested camera over about 200 ms. The first visibly changed image showed up only after the last input, and the six requested scales resulted in a single changed picture. Repeating the same gesture after returning to the saved view produced visible feedback within **12–14 ms**. Same-scale panning at DPR4 began within **6–22 ms** in both passes.

| 1000 × 800 CSS viewport | First visible change (ms) | Last input done (ms) | Final camera submitted, observed by rAF (ms) | Significant picture changes in window | Longest rAF gap (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| DPR4 pan, first | 6.0 | 203.2 | 223.0 | 6 | 18.6 |
| DPR4 pan, repeat | 21.6 | 202.8 | 222.2 | 6 | 18.4 |
| DPR4 zoom out, first | 340.5 | 202.8 | 341.5 | 1 | 18.7 |
| DPR4 zoom out, independent first | 325.0 | 204.3 | 326.1 | 1 | 17.4 |
| DPR4 zoom out, repeat | 11.5 | 201.8 | 229.6 | 6 | 17.2 |
| DPR2 zoom out, first | 350.6 | 201.9 | 342.9 | 1 | 57.4 |
| DPR2 zoom out, repeat | 14.1 | 201.1 | 231.6 | 7 | 17.2 |

The first affected handoff is the transition from the restored view to early zoom feedback. In the first DPR4 runs the requested camera changed after every input and rAF continued, while both the observed submitted camera and the captured image held the starting view. Same-DPR repeats and pan controls can present intermediate pictures. This supports investigating cold coverage of newly exposed content and the rule for showing a provisional zoom image. The dataset does not identify an individual cache miss, CPU/GPU stall or scheduling decision. It would take instrumented route and coverage measurements on this fixture to distinguish them.

## Workload and observations

- Normal root Web SDK `1.0.0.0`, clean `39259d71d20b1048e0e4d86ccda1aa2a4b350abf`, headless Chrome 158 using ANGLE Metal on an Apple M2. The file’s original saved camera was restored with the SDK defaults. Snapshot size is 1,784,817 bytes; both associated resources were published through the SDK. The source board contains 33 vector strokes, four shapes, three connectors, one sticky and one table. Its local diagnostic file is required to rerun this exact workload. The archived evidence contains aggregate pixel counts, image hashes and public camera observations. Board content and screenshots stay local.
- Restore one fresh document and browser context per case. Wait for the submitted camera to match the restored camera, for the current document generation to be presented and a further 1.2 seconds. Six synthetic DOM wheel events at a target cadence of 40 ms anchor at (500,400). Zoom uses `ctrlKey=true, deltaY=16` and moves from 0.638734 to 0.244567. Pan uses `deltaX=24, deltaY=12`. The repeated gesture starts at the same saved camera within 0.001 CSS pixel, retaining the same Runtime and document. “First” refers to this gesture after restore, not to a newly installed browser or a GPU driver cache reset.
- Chrome DevTools Protocol screencasting samples the canvas-only page’s composited output at up to 240 × 192, requesting every frame and acknowledging asynchronously. For each PNG, the analyzer decodes RGB and counts pixels changing by more than 8 in any channel. A significant change is at least 0.1% of the sample (47 pixels). First-visible time is from the first event dispatch to the first sample differing significantly from the pre-input picture. Subsequent counted changes compare successive samples. Durations use compositor capture timestamps and `performance.timeOrigin + performance.now()` for input. Captures show visible board motion independently of the public anchor layer. Capture cadence, capture overhead and clock resolution limit precision. These are headless compositor observations, not physical input-to-photon measurements.
- Each run monitored public `createAnchorLayer().readTransform()` once per rAF. The Web SDK updates that value from the submitted viewport. The frame loop continued for 6.5 seconds after the gesture. The invariant checks pin the final submitted transform, object count, document generation, available resources and clean build. A last visible change is distinct from a semantic receipt or a precise exact-render completion timestamp. DPR2 repeat had a further visible change near 364 ms, after camera motion was already visible.
- The original DPR4 zoom run produced its first valid capture, then its reset helper rejected the float translation round trip using exact equality. That first formal result is retained. The independent run used the same public `zoomAt` and `panBy` plus the 0.001 CSS-pixel reset tolerance. Only the repeat preparation changed. A separate earlier correctness pilot used larger wheel deltas reaching the minimum zoom; it is excluded from these results.

[Per-frame pixel comparisons and reduced metrics](compositor-metrics.json) · [Raw input, rAF, submitted camera and compositor timestamps](public-observations.json.gz)

## Reproduce

Serve the matching normal SDK root over HTTPS. Set `SDK_URL` to its base URL, `BOARD_FILE` to the original local diagnostic file, `PLAYWRIGHT` to the Playwright ES module and `CHROME` to a Chrome executable. The required diagnostic file SHA-256 is in each metrics row’s `fixtureSha256`. From the repository root, the following commands rerun the DPR4 zoom case, keep private images under ignored `out/` and derive metrics. Substitute DPR2 or `pan` to reproduce the controls. A rerun with the same fixture and build will produce new timing samples.

```sh
evidence=verification/evidence/performance/g5-perceptible-stalls/navigation
capture=out/g5-stall-navigation/zoom4
node "$evidence/measure.mjs" "$SDK_URL" "$BOARD_FILE" verification/sdk_web_diagnostic/board-file.mjs \
  "$PLAYWRIGHT" "$CHROME" "$capture" 4 zoomOut 2 6500
python3 "$evidence/analyze.py" "$capture" "$capture/results.json"
```

For a repair build, set `AXIOM_EXPECTED_REVISION` to the matching source revision and pass `--check-first-zoom` to the analyzer. The check requires at least two significant compositor image changes before the last wheel input. Set `AXIOM_IDLE_BEFORE_ZOOM_MS` to vary the idle time after restoration. The native `G5ColdZoomConnector` test verifies that idle preparation leaves the displayed frame alone and that the first navigation frame includes a connector newly exposed by zooming out.
