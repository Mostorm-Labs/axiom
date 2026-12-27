# W17 Session and checkpoint probes

The non-installed `axiom_w17_session` target links the private SDK Session,
Composition, semantic codec, Scene and Skia. Its platform supplies a raster
surface on both Native and WASM. It runs three attached Sessions.
One uses a 100-unit fixed width and the other hugs 25 + 35 units of padding.
Both hug 12 + 18 units vertically. The probe checks the audited calculation on
the accepted read view and separately hit-tests the published Scene before and
after a surface cycle. Diagnostic boxes never authorize Scene publication.

Each single-Frame case drains the actual forward, undo and redo packets. It captures the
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

The third Session uses the private design submitter with an attached data port.
The first transaction creates a horizontal root, its child Frame and a solid
rectangle. A second transaction replaces only the direct child's width
constraint on the root. The [sizing contract](../../docs/planning/sdk/design-state-v1-contract.md)
keeps the child's authored width at 40. FIXED 60 and FILL inside 120 place
the end-aligned 20-unit rectangle at x=40 and x=100. The probe reads both
published boundaries, checks the leaf placement and decodes all 2,400 PNG
pixels at each step, after surface recovery and in a fresh owner.

Only this resource-free three-object topology is admitted, with positive
bounded dimensions, equal heights and a single horizontal FIXED or FILL
constraint. The empty-Frame API still rejects child IDs. The private seed
supplies dimensions and color only. The owner allocates all three identities.
This probe exercises undo and redo for the original single-Frame cases.
For nested edits it checks History reservation and fresh-owner reset.

Run `ctest --test-dir "$WEB" -R '^W17Session$' --output-on-failure` and the
same command for `$NATIVE`. Both produce six cases when invoked directly.

## Strict browser acceptance

The guest command above defaults to strict mode. Require exit zero,
`mode: "strict-six"`, `nestedAccepted: true` and six ordered results.
The guest checks the fixed and hug retired/live pairs and both nested
revisions against the known document IDs and frontier sequences. Each result
must carry the requested SDK revision, matching case identity, `pngVerified`,
`snapshotVerified` and the matching `snapshotSha256`. Nested results require
`left` 40 then 100 and `checked` 2400 each. Historical four-case diagnostics
require an explicit trailing `--diagnostic-four` and emit `nestedAccepted: false`.

Run the synthetic protocol and pixel checks from the repository root with
`node verification/w17-frame/check-browser.mjs out/nest/wasm-cases.json`.
This command does not exercise Chrome or the SDK.
