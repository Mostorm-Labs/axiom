# W17 Session and checkpoint probes

The non-installed `axiom_w17_session` target links the private SDK Session,
Composition, semantic codec, Scene and Skia. Its platform supplies a raster
surface on both Native and WASM. It runs two independent attached Sessions.
One uses a 100-unit fixed width and the other hugs 25 + 35 units of padding.
Both hug 12 + 18 units vertically. The probe checks the audited calculation on
the accepted read view and separately hit-tests the published Scene before and
after a surface cycle. Diagnostic boxes never authorize Scene publication.

Each case drains the actual forward, undo and redo packets. It captures the
retired and live v4 checkpoints, opens each in a fresh Session, checks History,
decodes transparent and solid PNGs, then compares the serialized snapshot
byte-for-byte. Standard output contains only those checkpoints as JSON.
Use the same clean revision and locked Semantic and Skia packages on both
targets, with BUILD_TESTING, CANVAS_BUILD_RENDER, CANVAS_SEMANTIC_ENABLE_PROTOBUF
and CANVAS_RENDER_ENABLE_SKIA_HEADLESS enabled. Keep the Emscripten emulator
configured by emcmake. Build the Web SDK with AXIOM_BUILD_JS_SDK enabled.

```sh
cmake --build "$NATIVE" --target axiom_w17_session --parallel 1
cmake --build "$WEB" --target axiom_w17_session axiom_js_runtime --parallel 1
"$NATIVE/sdk/common/axiom_w17_session" >native.json
node "$WEB/sdk/common/axiom_w17_session.js" >wasm.json
"$NATIVE/sdk/common/axiom_w17_session" --reopen <wasm.json
node "$WEB/sdk/common/axiom_w17_session.js" --reopen <native.json
```

## W14 offline browser handoff

Stage the matching installed Web SDK directory containing `axiom.mjs`, its
resources and engine, one JSON output above, `verification/w17-frame/{guest,browser}.mjs`
and `tools/release/chrome_probe.mjs` with their relative layout preserved.
Run only in the verified W14 offline Linux arm64 guest after its browser
signature, isolation, namespace sandbox, renderer seccomp and WebGL2 preflight.
Use the guest's own HOME, TMPDIR, Node and Chrome. The driver creates a fresh
profile in guest temporary storage and serves only guest inputs on loopback.
Collect the JSON report with the W14 preflight evidence before VM teardown.

```sh
node verification/w17-frame/guest.mjs "$SDK_JS" wasm.json "$FULL_REVISION" "$CHROME"
```

The browser uses the public JS root, checks revision, clean status, real
presentation and WebGL2 contexts, then decodes both PNGs and recaptures each
checkpoint. Creation remains private. A Node result alone covers no browser
presentation or WebGL2 execution.

## Nested admission boundary

The [scoped contract](../../docs/planning/sdk/design-state-v1-contract.md)
defines derived constraint behavior. Changing parent sizing in the solver or
creating two independent documents cannot demonstrate an accepted nested edit.
The attached Session rejects child constraints on the first empty Frame and a
second creation on the populated owner. In particular:

* `CanvasEditingRuntime::createEmptyFrame` requires an empty store and absent
  root. `boundedFirstEmptyFrameInput` in `runtime/semantic/src/design_state_plan.cpp`
  binds exactly one new object identity to the envelope's creation OperationId.
  Each additional object needs a distinct Runtime allocation, live document
  identity with verified provenance, Placement parent and sibling OrderKey.
  Adoption of existing objects needs owner evidence. Text additionally needs
  scoped paragraph identities, manifest entries and verified measurements.
* An edit of that graph needs complete before/after transitions, validated
  direct-child constraints, the attached publication reservation, ledger and
  guarded inverse/retirement plan. A calculation marked `kNeedsFinalValidation`
  supplies none of those rights.
* `firstFrameCheckpoint` and wire preflight in `runtime/semantic/src/snapshot.cpp`,
  `SnapshotBootstrapper::restore` and `prepareFirstFrameRecovery` in the Scene
  coordinator accept at most one live root and exactly one identity. A nested
  checkpoint requires coordinated whole-graph validation, bounded staging of
  parent-local layout into world geometry and atomic publication of the same
  generation. No extra public command or broader checkpoint reader is enabled.
