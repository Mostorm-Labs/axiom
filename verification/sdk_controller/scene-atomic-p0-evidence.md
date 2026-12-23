# Scene atomic P0 local evidence

The private local Scene JSON sample was read in place; it is not included in
this repository. It contains 325 objects: 309 shapes and 16 compact round
strokes. All 325 transforms have identity linear components. The existing
incremental API imported the entire scene and exported 325 objects in the same
order with SDK-normalized equivalent values. It produced 325 Operations.
The atomic API rejected the full mixed scene with `UNSUPPORTED_ATOMIC` before
any write. Its 309 shapes imported as one Operation, preserved their order and
SDK-normalized values, survived Operation replay and Snapshot reopen, and were
undone and redone as one action. First, middle, last and duplicate invalid
items left generation, history, selection, index and DataPort status unchanged.
The opt-in `local_scene_atomic_probe.mjs` runs these checks with
`AXIOM_LOCAL_SCENE` pointing to the local file and a native transport host as
its argument. It prints counts and check names only.

## Authority gap

The current manifest points to the frozen ObjectKind registry, which admits
VectorStroke kind version 1 only, and the Operation structural authority,
which specifies payload version 1 and a keyed canonical `InsertObjects` set.
The later `docs/planning/ink-v2/compact-stroke-v1-contract.md` implementation
binding describes VectorStroke kind version 3 and `AddStroke` payload version
3. It does not authorize mixed shape/compact-stroke `InsertObjects`. The
validator introduced by commit `6c46f540c` currently accepts payload version 1
without excluding compact content, but implementation behavior does not settle
the current-authority gap or establish older-reader compatibility. No relevant
current erratum or decision was found in the manifest-listed authority, the
authority corpus, ADRs, ink-v2 correction/decision records, or the relevant
compact-stroke and validator history.

The smallest decision needed is whether and how a single Operation may carry
both existing shapes and compact strokes, including its envelope and capability
semantics, canonical ordering, validation, undo and replay. A separate approved
authority/refreeze and any required protocol/version work must precede enabling
that path. Old readers must be tested with actual mixed packets and snapshots to
prove they reject the whole unsupported unit without mutation or silent data
loss; negotiated supported readers must round-trip, replay, undo and reopen the
same bytes. Until then, mixed requests remain rejected rather than split or
converted.

## Local measurements

Apple M2, 24 GiB, macOS Darwin 27.2.0, Node v22.14.0; Release native Runtime
and portable controller over a fresh local Session per sample, DataPort attached
with 4096 packets and 128 MiB. Both paths use the same objects for each case.
One warmup per path preceded the measured samples; order alternated. RSS was
sampled every 25 ms and at the end, and does not establish a true peak. Host RSS
is the native Session process; JS RSS is the separate, reused Node process. The
sampling itself adds overhead. The 4096 run used three samples; 309 and 325
were remeasured with five samples after initial concurrent build activity. These
are local observations, not Web/RN/Windows results or a performance SLA.

| Case | API | Median time (range), ms | Median sampled host peak / increase, MiB | Median sampled JS peak, MiB | Packets |
| --- | --- | ---: | ---: | ---: | ---: |
| Private sample shapes, 309 | atomic | 20.79 (19.27–22.77) | 22.69 / 10.61 | 69.34 | 1 |
| Private sample shapes, 309 | incremental | 162.07 (78.04–292.49) | 21.23 / 9.09 | 69.34 | 309 |
| Synthetic shapes, 325 | atomic | 18.39 (17.85–19.54) | 23.27 / 11.17 | 72.70 | 1 |
| Synthetic shapes, 325 | incremental | 83.68 (79.54–90.71) | 21.06 / 9.00 | 72.83 | 325 |
| Synthetic shapes, 4096 | atomic | 474.32 (442.49–644.26) | 118.14 / 106.09 | 85.39 | 1 |
| Synthetic shapes, 4096 | incremental | 29810.85 (28948.43–31760.30) | 140.20 / 128.14 | 99.89 | 4096 |

The 4096 and smaller measurements were separate runs; they use the same
synthetic shape generator and settings but should not be treated as a single
controlled performance study. Raw aggregate-only samples are in the local
handoff directory as `C-bench.json` and `C-bench-small.json`. Reproduce with
`scene_atomic_benchmark.mjs`, a native transport host, and optionally
`AXIOM_LOCAL_SCENE`; `AXIOM_BENCH_CASES` and `AXIOM_BENCH_REPEATS` select
cases and sample count.
