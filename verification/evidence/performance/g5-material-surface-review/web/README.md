# Web SDK writing sample

The public Web SDK demo at revision `5e182016b40f416c7f8b5a92286f455a42f11ccf` produced 18 strokes on an Apple M2. Chrome 158.0.8127.38 ran headless with ANGLE Metal. The normal Release package reported SDK 1.0.0.0, had the CPU pending erase worker enabled, and used the desktop 256/512/64 MiB cache settings. The manifest contains SHA-256 hashes of the served SDK files before browser instrumentation. The measurements used Node 22.14.0 and Playwright 1.62.1.

Each DPR/brush pair started in a new browser context with an empty 1000 × 650 CSS pixel document. The three successive strokes used size 32 and the same sinusoidal trajectory at different vertical positions. Each stroke delivered 40 mouse moves to the Web pointer adapter. The runner waited two animation callbacks after each move. This spaces inputs about 50 ms apart on this setup. DPR 2 and 4 produced actual 2000 × 1300 and 4000 × 2600 drawing buffers. Each stroke ended with the expected object count and matching committed and presented generations.

`firstFrameAfterMoveWasm` is the browser thread's synchronous time in the first SDK frame WASM call and response decode following each confirmed move. All 120 observed moves per cell had an immediately following frame call. `moveWasm` measures pointer processing at the same boundary. `upWasmMs` and `firstFrameAfterUpWasmMs` list the release and subsequent first frame separately in stroke order. `movePlusTwoRaf` includes CDP and browser scheduling. GPU completion and compositor display time require separate instrumentation. The small document and paced input leave high-rate stylus input and dense, edited documents unmeasured.

| Brush | Revision | DPR 2 first-frame p95 (ms) | DPR 4 first-frame p95 (ms) |
| --- | ---: | ---: | ---: |
| Round | 4 | 7.4 | 13.4 |
| Chalk | 3 | 1.9 | 2.9 |
| Crayon | 3 | 0.9 | 3.5 |

Individual frames had larger tails. The largest chalk sample at DPR 2 took 41.8 ms. The largest crayon sample at DPR 4 took 35.3 ms. Across all six brush/DPR cells the first release call took 11.2–27.7 ms, and the next two release calls took 0.4–1.1 ms.

## Replay

Use a complete, same-build Web SDK demo directory. The captured build used the repository's locked Web Semantic and Skia packages. From the repository root, serve the built directory on the LAN with a test certificate whose SAN covers the advertised address. Keep the private key outside that directory.

```sh
python3 verification/sdk_web_external/consumer/serve.py \
  --directory "$AXIOM_WEB_DEMO_DIR" --host 0.0.0.0 --port 4396 \
  --tls-cert "$AXIOM_DEMO_TLS_CERT" --tls-key "$AXIOM_DEMO_TLS_KEY"
```

Set `AXIOM_DEMO_URL` to the full HTTPS URL ending in `/example.html`, `AXIOM_CHROME` to the Chrome executable, `AXIOM_PLAYWRIGHT` to Playwright's `index.mjs`, and `AXIOM_SDK_REVISION` to the commit actually used to build the SDK. The captured run used the following command shape after packaging its runner. The Playwright test context can accept the local development certificate with `--allow-test-cert`. A normal browser may require site-specific certificate approval. Use `--angle metal` to reproduce the captured macOS backend. For other platforms, omit this flag and inspect the reported GPU string.

```sh
suite=verification/evidence/performance/g5-material-surface-review/web
node "$suite/measure.mjs" --url "$AXIOM_DEMO_URL" \
  --chrome "$AXIOM_CHROME" --playwright "$AXIOM_PLAYWRIGHT" \
  --revision "$AXIOM_SDK_REVISION" --angle metal --allow-test-cert \
  --output out/g5-material-surface-review/web-replay.json.gz
python3 "$suite/summarize.py" out/g5-material-surface-review/web-replay.json.gz \
  out/g5-material-surface-review/web-replay-summary.json
```

To verify the committed measurements without launching Chrome, reduce the raw samples and compare the generated JSON.

```sh
suite=verification/evidence/performance/g5-material-surface-review/web
python3 "$suite/summarize.py" "$suite/raw.json.gz" out/g5-material-surface-review/web-summary.json
cmp "$suite/summary.json" out/g5-material-surface-review/web-summary.json
```
