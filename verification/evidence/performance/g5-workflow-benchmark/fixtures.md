# Mixed interaction boards

Pass `fixtures/mixed-100`, `fixtures/mixed-1000` or `fixtures/mixed-10000` to the workflow runner. Each directory contains a compressed Semantic snapshot, its restore metadata, and a 16 × 16 checkerboard PNG. The font path in the metadata points to the checked-in Excalifont asset. Resolve resource paths relative to the fixture directory. Open with `builtinFonts: false`, publish both resource bindings, and wait for the restored camera and document to present before starting a settled-board measurement.

| Board | Shapes | Images | Tables | Text | Connectors | Round | Chalk | Crayon |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | 55 | 7 | 7 | 7 | 6 | 6 | 6 | 6 |
| 1,000 | 167 | 119 | 119 | 119 | 119 | 119 | 119 | 119 |
| 10,000 | 1,292 | 1,244 | 1,244 | 1,244 | 1,244 | 1,244 | 1,244 | 1,244 |

The eight isolated targets in the first row provide comparable hit points across sizes. A separate 8 × 6 block gives the rectangle and bulk-drag tests an exact 48-ID oracle. Coordinates and IDs are in `fixture.json`. Each stroke has 32 pressure-bearing knots and uses one of the SDK demo's round, chalk or crayon brush configurations. All tables have four empty cells, all images share one PNG, and text objects share the same font. These cases exercise scene and interaction scaling with a small resident resource set.

The remaining objects occupy a fixed 32-column grid. Increasing the board from 1,000 to 10,000 extends the board vertically and keeps the initial visible workload comparable at the same camera and viewport. The separate dense shape fixtures in the G5 complex-scale matrix cover overlapping visible-object growth.

## Copy a standalone fixture

From the repository root, this command verifies all SHA-256 hashes and copies the snapshots, metadata, resources, and font license to a standalone directory.

```sh
suite=verification/evidence/performance/g5-workflow-benchmark
python3 "$suite/fixtures.py" --materialize out/g5-workflow-inputs 100 1000 10000
```

## Regenerate from Semantic objects

Use a native CMake build already configured with the repository's locked Semantic SDK, core dependencies, and the ink module. Set `AXIOM_NATIVE_BUILD` to that build directory. The optional include adds a private executable excluded from the default build.

```sh
suite=verification/evidence/performance/g5-workflow-benchmark
cmake -S . -B "$AXIOM_NATIVE_BUILD" \
  -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES="$PWD/$suite/fixture-target.cmake"
cmake --build "$AXIOM_NATIVE_BUILD" --target axiom_g5_mixed_fixture
python3 "$suite/fixtures.py" --binary "$AXIOM_NATIVE_BUILD/axiom_g5_mixed_fixture" \
  out/g5-workflow-inputs 100 1000 10000
```

The generator binds the snapshot's canonical requirements and digests, encodes it with the Semantic codec, and checks its decoded object count and document digest. The wrapper records the uncompressed snapshot SHA-256 in the restore metadata. Use this fingerprint when comparing runs.
