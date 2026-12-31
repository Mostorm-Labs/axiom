# Overlay local performance observation

2026-12-31, Apple M2, 24 GiB RAM, macOS 27.2.1, Chrome 159.0.8154.113
headless with ANGLE/SwiftShader, Emscripten 6.0.6 and the locked Web SDKs.
`verification/sdk_js/overlay_performance.html` created 10,000 shapes, then ran
each case for approximately 2.1 seconds with 20 cursor updates every 50 ms.
The scene setup took 11,175.9 ms. These are local observations, not a performance guarantee.

| Highlight IDs | Cursor updates | rAF interval p50 / p95 / max (ms) | `set` call p95 (ms) | JS heap sample (bytes) |
| --- | ---: | ---: | ---: | ---: |
| 1 | 840 | 16.7 / 16.8 / 33.3 | 0.1 | 5,953,583 |
| 3 | 840 | 16.7 / 16.7 / 16.8 | 0.1 | 7,054,323 |
| 256 | 840 | 16.7 / 16.7 / 33.3 | 0.1 | 8,333,683 |

The post-dispose JS heap sample was 8,345,327 bytes without a forced collection.
These samples do **not** measure allocation counts or establish reclamation, and
`requestAnimationFrame` intervals are not CPU/GPU frame execution times. The
build did not instrument geometry recomputations or native/WASM heap allocations.
Production GPU coverage remains open.

## Instrumented diagnostic run

A separate timing-enabled build on the same machine and browser recorded the
following numbers. Instrumentation and console output affect performance; these
are not interchangeable with the uninstrumented observations above. Each phase
had 20 cursors updated at 20 Hz for about 2.1 seconds.

| Highlight IDs | Preparation calls | Indexed object lookups | Transformed AABBs | Observed vector growths / requested bytes | Preparation p95 (ms) | Frame attempt p95 (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 17 | 1 | 0 | 98 / 48,448 | 0.1 | 82.2 |
| 3 | 24 | 3 | 0 | 147 / 72,688 | 0.1 | 14.2 |
| 256 | 39 | 256 | 0 | 399 / 1,923,232 | 0.1 | 13.4 |

The frame attempt samples include all recorded frame roles, including canonical
work; they measure instrumented CPU-side attempts, not GPU completion or end-to-end
latency. There were 34, 49 and 113 samples respectively, so the p95 values are
not stable benchmarks. Timing resolution was approximately 0.1 ms. The geometry
counter tracks transformed AABBs in overlay preparation only; the test shapes
did not require transforms. Vector growths count only the presentation and
highlight-bounds vectors, with cumulative requested capacity bytes, not all
allocations or live memory. An unrelated document edit caused 256 indexed
lookups in one preparation; subsequent disposal produced zero layers, visible
marks, highlight cache entries and label cache entries.

Chrome DevTools forced a renderer GC before and after disposal. Whole-renderer
JS used heap changed from 13,064,196 to 12,734,364 bytes; embedder heap changed
from 755,448 to 451,440 bytes. These samples are not attributable solely to
overlays and do not establish WASM/native or GPU allocation reclamation. Native
allocation totals, GPU retirement and physical-GPU behavior remain unmeasured.
