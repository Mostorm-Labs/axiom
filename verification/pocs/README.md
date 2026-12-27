# Historical verification projects

Use [demos](../../demos/README.md) to exercise the shipping SDK and
[apps](../../apps/README.md) for WPF annotation or brush debugging.
These older experiments have separate entry points. A fresh CMake configure
does not enable any of them. Existing build trees retain cached choices.

| Project | Entry point | Retained dependency |
| --- | --- | --- |
| [POC-01 Shared Engine](shared_engine/README.md) | `host-debug` | G0 semantic bootstrap, fixed source identifiers and golden data |
| [POC-02 Ink Engine](ink_engine/README.md) | `poc02-host-debug` | Local replay and POC-03 integration |
| [POC-03 Large Scene](large_scene/README.md) | `poc03-host-debug` | Local RF-01 scene adapter and integrated ink |
| [POC-04 Rich Text](rich_text/README.md) | Standalone CMake project | [IME validation](rich_text/validation/) and the Skia smoke consumer |
| [POC-05 Hybrid Surface](hybrid_surface/README.md) | `poc05-host-debug` | Experimental native and RN overlays |

From the repository root with the locked core dependencies available, select a
profile explicitly. The original `out/<preset>/pocs/` executable layout remains
valid.

```sh
cmake --preset host-debug
cmake --build --preset host-debug
ctest --preset host-debug --output-on-failure
```

The POC-03 host preset enables the scene adapter. Full Runtime verification
continues to use the RF-01 and G3 profiles. Historical outcomes and unresolved
physical gates retain their original scope. See [archived reports](../../docs/history/README.md).

The G4.5–G4.7 qualification profiles use the brush lab and Runtime fixtures.
The retired ImGui workbench is available at earlier revisions for historical
reproduction. Use the [SDK demos](../../demos/README.md) for interactive
verification of current builds.

## Ownership and execution scope

| Owner | Entry and protected behavior | Frequency |
| --- | --- | --- |
| Shared engine | host-debug fixed replay and POC-01 determinism, G0 bootstrap in g0-conformance.yml | Selected core PRs and full regression, plus explicit local runs |
| Ink | poc02-host-debug brush replay and optional POC-03 bridge | Local opt-in after changes to the experiment |
| Scene | poc03-host-debug indexing, scene adapter and optional integration | Local opt-in. Keep RF-01 production validation separate |
| Text | rich_text standalone tests, IME inputs, optional paragraph backend | Specialist reproduction. The SDK smoke consumer has its own workflow |
| Hybrid surface | poc05-host-debug and its POC-03 dependency | Local opt-in only, including the RN overlay |
| G5 | `python3 tools/ci/historical.py g5` checks pixel residuals and prepared-body attribution | Local specialist subset. Active render drivers still follow the PR selector |
| Physical host | g0-physical.yml | Explicit hardware preflight. No substitute for platform or simulator results |

No extra scheduled or release jobs are registered by this index. Use
`python3 tools/ci/historical.py inventory` to check the [frozen index](../../tools/ci/legacy-inventory.tsv).
It contains the 227 declaration files and 42 standalone entries without a
reference or dynamic hint in the original c99773b audit. A basename hit is
a lead, not execution proof. The object column records the pre-cleanup blob.
All 269 existed unchanged at c0b5d08e. The two same-directory G5 pose tests
had one blob, one crossframe snapshot, one feedback executable and identical
assertions. Keep the crossframe copy. Recreate the former alias with
`git restore --source=c0b5d08e -- verification/tests/g5_long_query_preparation_pose.test.mjs`
only if an external runner still needs it. The snapshot-dependent drag
test requires its original .aegis inputs. The pixel witness can run alone.
The table is historical, so new tests belong to their owner and current
registration rather than extending the 269 count.

All root CTest presets now fail on an empty selection. Run the matching
configure and build before testing. A missing toolchain or a missing archived
capture is an unresolved prerequisite, never a passing verification.
