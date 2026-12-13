# Historical verification projects

Use [demos](../../demos/README.md) to exercise the shipping SDK and
[apps](../../apps/README.md) for WPF annotation or brush debugging.
These older experiments have separate entry points. A fresh CMake configure
does not enable any of them. Existing build trees retain cached choices.

| Project | Entry point | Retained dependency |
| --- | --- | --- |
| [POC-01 Shared Engine](shared_engine/README.md) | `host-debug` | G0 semantic bootstrap, fixed source identifiers and golden data |
| [POC-02 Ink Engine](ink_engine/README.md) | `poc02-host-debug` | Manual CI, replay and POC-03 integration |
| [POC-03 Large Scene](large_scene/README.md) | `poc03-host-debug` | Manual CI, RF-01 scene adapter and integrated ink |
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

## Debug UI

The [ImGui workbench](../legacy_debug_ui/CMakeLists.txt) serves the G4.5–G4.7
verification profiles and the [minimal host](../minimal_runtime_host/).
Use `AXIOM_BUILD_DEBUG_UI=ON` with `AXIOM_DEBUG_UI_PROFILE=full` for those
builds. The selection summary and control router tests need Runtime Composition.
The `debug_ui/` build directory and `canvas_debug_ui` target are preserved.
Web and RN Demo settings live in the [shared controls](../../demos/shared/).
