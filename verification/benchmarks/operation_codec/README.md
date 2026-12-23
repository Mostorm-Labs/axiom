# Native Operation codec baseline

From the repository root, with CMake 3.30+, Ninja and the locked Semantic SDK:

```sh
python3 tools/setup_build_environment.py --semantic --facts-output /tmp/axiom-operation-bench-facts.json --status
python3 - <<'PY'
import json, subprocess
f = json.load(open('/tmp/axiom-operation-bench-facts.json'))['environment']
subprocess.run(['cmake', '-S', '.', '-B', '/tmp/axiom-operation-bench-build', '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=OFF', '-DCANVAS_BUILD_SEMANTIC=ON',
    '-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON', '-DAXIOM_BUILD_OPERATION_CODEC_BENCHMARK=ON',
    '-DAXIOM_PROTOC='+f['AXIOM_PROTOC'], '-DCMAKE_PREFIX_PATH='+f['CMAKE_PREFIX_PATH']], check=True)
PY
cmake --build /tmp/axiom-operation-bench-build --target axiom_operation_codec_benchmark --parallel 4
/tmp/axiom-operation-bench-build/runtime/semantic/axiom_operation_codec_benchmark
```

Single-thread, 31 batches per mode; CSV latency values are median and nearest-rank p95 of batch mean microseconds per operation, not individual request percentiles. Fixed input is generated once before timing; each mode warms up. Throughput uses the original encoded wire size and median latency, including for edit/re-encode. Results are consumed; round-trip payload equality, edited field equality, envelope and structure are checked before timing. Semantic codec allocations, destructors, encode normalization and structural validation, and decode preflight/mapping are included; sample creation, explicit preflight validation, I/O, storage, engine stateful admission and runtime/Node/WASM/FFI crossings are excluded. The edit changes first width or first knot x; it does not model a general object traversal or JavaScript object conversion. Synthetic deterministic compact knots are representative size probes, not captured product telemetry. All samples use canonical protobuf with schema 1; size uses payload 1 and compact stroke payload 3.

## Observed baseline, 2026-12-22

Axiom base revision `b50709eb54eb6049ec5739fe364f78d89b2953c8`, with the benchmark and opt-in build entry as the only source modifications. Apple M2, 8 cores, 24 GiB RAM, macOS 27.2.1 arm64; Apple clang 21.0.0, CMake 4.0.1, Ninja, CMake Release (`-O3 -DNDEBUG`), C++20, libc++, Semantic SDK v2 `14e3d492c9b7f970`, Protobuf 36.0 prebuilt Release. One run in a shared OS environment, no CPU pinning; no independent benchmark process replicates.

| Sample | Original wire bytes | Mode | Batch iterations | Median us/op | p95 us/op | ops/s | MiB/s |
|---|---:|---|---:|---:|---:|---:|---:|
| size 1 | 88 | encode | 1000 | 1.443 | 1.919 | 693161 | 58.172 |
| size 1 | 88 | decode | 1000 | 0.965 | 1.143 | 1036001 | 86.945 |
| size 1 | 88 | edit_encode | 1000 | 2.385 | 2.590 | 419324 | 35.191 |
| size 100 | 4050 | encode | 100 | 36.571 | 40.884 | 27344 | 105.612 |
| size 100 | 4050 | decode | 100 | 19.871 | 23.552 | 50324 | 194.370 |
| size 100 | 4050 | edit_encode | 100 | 56.294 | 59.606 | 17764 | 68.611 |
| compact 128 knots | 2704 | encode | 100 | 8.856 | 9.172 | 112920 | 291.191 |
| compact 128 knots | 2704 | decode | 100 | 2.726 | 2.837 | 366859 | 946.033 |
| compact 128 knots | 2704 | edit_encode | 100 | 11.973 | 12.367 | 83525 | 215.388 |
| compact 2048 knots | 37270 | encode | 10 | 87.013 | 125.442 | 11493 | 408.487 |
| compact 2048 knots | 37270 | decode | 10 | 10.792 | 11.283 | 92665 | 3293.621 |
| compact 2048 knots | 37270 | edit_encode | 10 | 96.763 | 99.308 | 10335 | 367.327 |
| compact 16384 knots | 295320 | encode | 2 | 632.167 | 696.792 | 1582 | 445.514 |
| compact 16384 knots | 295320 | decode | 2 | 63.188 | 76.625 | 15826 | 4457.196 |
| compact 16384 knots | 295320 | edit_encode | 2 | 697.062 | 770.625 | 1435 | 404.037 |

Compact stroke encoding dominates its decode-and-edit path in this run; this observation is not a profiling attribution. The 2-operation large-stroke batch and 31 batches limit tail inference. Measured throughput uses original input bytes once, not total memory traffic; decode may use compact payload representations and results are hot-cache repeated input. These numbers do not measure or predict Node/npm binding, copying, object projection, storage, or server network cost.
