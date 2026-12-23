# Per-reader unknown-field benchmark

Run on Apple M2, macOS 27.2.1, Node 22.14.0, protobuf.js 8.8.1; descriptor compiled from the repository proto with the locked `protoc`. The five inputs are the native SemanticCodec benchmark fixtures, with either no added unknown fields or simulated future top-level bytes and uint64 fields plus two nested repeated bytes fields in the operation ID. The future fields are synthetic, not a historical schema. For each input, a fresh Reader has `discardUnknown` set per call; the static default is unchanged. Encode uses a predecoded message, decode and edit+encode create a Reader per operation; edits are the same width or first compact-knot x as the previous baseline. The retained result is decoded by a synthetic newer descriptor and checks bytes, repeated values, uint64 max and the edit; default discard is confirmed to lose the future values. A separate simulated future oneof is retained on the wire, but an older reader cannot know whether an unknown payload field is a oneof arm; safe editing must reject unknown payloads or forward the original bytes unchanged. Native SemanticCodec rejects these unknown-field inputs, so they cannot be replayed by this old runtime.

The CSV gives all 60 scenarios, median and nearest-rank p95 of 31 batch means, ops/s, and MiB/s; each mode warms up for at least 200 ms. On this single run, edit+encode preservation versus discard with unknown fields changed medians by +45.2%, +1.2%, +11.2%, +3.6%, and -0.9% for single size, batch, and 128/2048/16384-knot strokes; without unknowns the corresponding differences were +0.5%, -2.3%, +2.4%, +25.7%, and -0.2%. Small differences and anomalous changes are measurement noise candidates, not a causal attribution; no process replications or CPU pinning. Allocation, GC and preserving borrowed unknown bytes are included, but schema loading, fixture generation, validation and disk I/O are outside timing.

Reproduce descriptor and native fixtures as in `README.md`, then:

```sh
npm ci --prefix verification/benchmarks/operation_codec/protobufjs --no-audit --no-fund
node verification/benchmarks/operation_codec/protobufjs/unknown-benchmark.cjs /tmp/axiom-operation-descriptor.pb /tmp/axiom-parser-fixtures > unknown-benchmark.csv
```
