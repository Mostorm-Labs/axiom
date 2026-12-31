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
Those measurements, a forced-GC/retirement check and production GPU coverage
remain open; no conclusions about their values should be inferred from this run.
