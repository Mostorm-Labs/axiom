# Web writing measurements on 39259d71

The installed normal Web SDK and its demo came from a fresh Release build of a clean checkout of `39259d71d20b1048e0e4d86ccda1aa2a4b350abf`. The build used the locked Web Semantic SDK, host protoc, and prebuilt WebGL2 Skia SDK. CPU pending erase was enabled. The desktop budget settings were 256 MiB cache, 512 MiB shared and 64 MiB per entry. The diagnostic demo and G5 trace instrumentation were disabled. The installed files are identified by [SHA-256](sdk-sha256.json).

The unmodified [writing probe](../../web/measure.mjs) and [summary script](../../web/summarize.py) also produced the 5e182016 reference. Each case used a fresh 1000 × 650 CSS pixel page. The three successive size-32 strokes had the same sinusoidal trajectory. Each had 40 confirmed CDP mouse moves, with two animation callbacks awaited after each move. The observed ≈50 ms between samples includes automation and browser scheduling. The primary measurement is synchronous browser-thread elapsed time inside the first SDK frame WASM call and response decode after each confirmed move. GPU completion, compositor presentation latency, high-rate stylus input and dense boards require other measurements.

Chrome 158.0.8127.38 ran headless on ANGLE Metal / Apple M2. The public Runtime reported `sdkVersion=1.0.0.0`, `sourceRevision=39259d71…`, and `dirty=false` in every case. Each of the 18 strokes reached the matching presented generation.

| Brush | Preset | DPR 2 p95 / max (ms) | DPR 4 p95 / max (ms) | Prior DPR 2 / 4 p95 (ms) |
| --- | ---: | ---: | ---: | ---: |
| Round | 4 | 6.5 / 7.1 | 10.5 / 12.2 | 7.4 / 13.4 |
| Chalk | 3 | 1.2 / 44.9 | 2.4 / 39.6 | 1.9 / 2.9 |
| Crayon | 3 | 0.7 / 43.9 | 3.6 / 37.8 | 0.9 / 3.5 |

Each of the four chalk and crayon maxima occurred on the first move of the first stroke in a fresh browser context. These were the only four observed move-following frame calls above 16.7 ms across all 720 samples. This localizes the observed spikes to first use in this workload. Identifying their cause would require a first-use trace.

The first synchronous pointer-up call in each new context took 11.0–15.7 ms. Subsequent up calls took 0.4–1.1 ms. A single pass on each revision leaves run-to-run variation in the comparison.

### Demo callback observation

A separate three-stroke DPR 4 crayon run measured synchronous execution of the normal Demo state-change handler and the frame callback that schedules the floating toolbars. The writing window begins immediately before pointer down and ends after the two animation callbacks following the last move. The release window includes pointer up and continues until the presented generation is observed. Deferred DOM layout, painting and later scheduled work are outside callback duration. Values below the resolution of the browser clock can round to 0.0 ms.

| Phase | Callback | Calls in three strokes | Max synchronous duration (ms) |
| --- | --- | ---: | ---: |
| Writing | onChange | 3 | 1.2 |
| Writing | onFrame | 0 | — |
| Release | onChange | 6 | 1.4 |
| Release | onFrame | 3 | 0.0 |

### First use after switching brushes

Each row started in its own empty DPR 4 document in the same Chrome process. Each stroke had six confirmed moves and used size 32. The runner switched on the same Runtime, checked the selected family, verified each input phase and the next frame, and waited for the expected object count and presented generation. There were no preliminary strokes.

| Stroke order in one document | First frame after the first move of each stroke (ms) |
| --- | --- |
| Round → Chalk → Crayon → Chalk | 4.1 → 25.3 → 16.1 → 0.8 |
| Crayon → Chalk → Round → Crayon | 0.6 → 16.8 → 6.4 → 1.0 |
| Chalk → Crayon → Round → Chalk | 35.2 → 8.8 → 7.8 → 0.5 |

The first use of chalk remained expensive in both documents that already contained another brush. Returning to chalk in the same document took under 1 ms in both observed cases. First use of crayon varied from 0.6 to 16.1 ms. These samples justify tracing first activation by material. Each order ran once and the browser process was shared, so cross-context caches and order effects can contribute.

## Replay

Use the same-build installed `js` directory, a current LAN HTTPS URL ending in `/example.html`, Chrome, and Playwright as in the [original replay instructions](../../web/README.md#replay). The standard demo can start a document once the browser accepts the LAN development certificate. Export `AXIOM_DEMO_URL`, `AXIOM_CHROME`, and `AXIOM_PLAYWRIGHT` for the machine running the probe.

```sh
suite=verification/evidence/performance/g5-material-surface-review
capture=out/g5-replay-39259d71
mkdir -p "$capture"
node "$suite/web/measure.mjs" --url "$AXIOM_DEMO_URL" \
  --chrome "$AXIOM_CHROME" --playwright "$AXIOM_PLAYWRIGHT" \
  --revision 39259d71d20b1048e0e4d86ccda1aa2a4b350abf --angle metal --allow-test-cert \
  --output "$capture/raw.json.gz"
python3 "$suite/web/summarize.py" "$capture/raw.json.gz" "$capture/summary.json"
node "$suite/rebase-39259d71/web/demo-callbacks.mjs" \
  "$AXIOM_DEMO_URL" "$AXIOM_CHROME" "$AXIOM_PLAYWRIGHT" "$capture/demo-callbacks.json"
node "$suite/rebase-39259d71/web/brush-switch.mjs" \
  "$AXIOM_DEMO_URL" "$AXIOM_CHROME" "$AXIOM_PLAYWRIGHT" "$capture/brush-switch.json"
python3 "$suite/rebase-39259d71/web/check.py" "$capture"
```

Run `python3 verification/evidence/performance/g5-material-surface-review/rebase-39259d71/web/check.py` to check the saved measurements. It verifies the embedded SDK revision and clean flag and regenerates the summary from all 720 measured moves.
