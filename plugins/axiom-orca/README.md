# Axiom Scene editor for Orca

This local development plugin registers an isolated-frame editor and blank new
file template for `.axiom.json`. Orca owns the document buffer, dirty state and
save; the Axiom Web Runtime owns editing, selection and undo. The file is the
#194 Scene JSON v1 interchange subset, not a canonical `.axiom` or Axis store.
See `sdk/api/scene-json.md` for supported objects, font rules and limits.

Select a shape to move it, double-click a text object to edit it, and use Undo
or Cmd/Ctrl+Z. Shapes and labels in the login fixture are separate objects:
moving only a shape leaves its label where it was. Connectors remain bound.
Undo stops at the scene loaded from the host, so it cannot remove the import
operations themselves; if edits happen to return exactly to that scene this
conservative fence also stops further undo.
Saving finishes the active text session and exports the current scene. Before a
scene is written, the editor imports and re-exports it in a separate Runtime;
an unsupported edit blocks saving rather than silently dropping content. Undo
may recover an unsupported edit. The host buffer is marked dirty while such an
edit is held. Keep the tab open while recovering it: the Runtime contains the
held edit, while the displayed copyable draft is the last representable scene.

External changes are read through `orca.document.session`. Disjoint changes to
existing objects are merged and validated in a separate Runtime. Conflicting
edits, structural changes on both sides, malformed input, and unsupported
content block saving and show a copyable local draft; resolve the source and
reopen the file after preserving that draft. A scene replacement rebuilds the
Runtime and resets its undo history and view. A byte-different outside document
that decodes to the current scene does not replace the Runtime. The editor does not claim Axis
durability, cloud sync, or atomicity for SDK import; an incomplete candidate is
discarded without replacing the live board. Read-only documents are not edited.

## Build and load locally

Use the locked consumer dependencies and the target toolchain; do not rebuild
Semantic or Skia from source. The following builds a local unqualified SDK;
choose the accepted prebuilt Skia SDK root and matching Emscripten installation:

```sh
python3 tools/setup_build_environment.py --core --semantic --target web-wasm32 --facts-output out/build-environment.json --status
python3 tools/setup_build_environment.py --semantic --target web-wasm32 --offline --status
python3 plugins/axiom-orca/probe/build-web.py --facts out/build-environment.json \
  --skia "$AXIOM_SKIA_WEB_SDK_ROOT" --emsdk "$EMSDK" --build out/orca-web
python3 plugins/axiom-orca/stage.py --web-sdk out/orca-web/sdk/web --output out/axiom-editor-plugin
orca plugin validate out/axiom-editor-plugin
orca plugin dev load out/axiom-editor-plugin
```

Review the access and repeat the printed `dev load` command with its approval
fingerprint. This is a development folder, not a global plugin installation;
the user can remove it with `orca plugin dev unload out/axiom-editor-plugin`.
The staged directory contains the matching JS, WASM, startup fonts, worker
assets and licenses. If the staging output exists, choose a fresh path. Desktop
Orca with isolated frames enabled is required; browser clients open Source.

## Verification

```sh
orca plugin test plugins/axiom-orca
node --test verification/sdk_js/scene_json_validation_test.mjs
node plugins/axiom-orca/probe/editor-browser.mjs out/editor-browser-test \
  out/orca-web/sdk/web out/integration-196/login.axiom.json
```

The last command needs Node 22.14 or later and Chrome at the path in the script;
pass a fresh output directory and a local copy of the #196 login fixture. It
uses real Web/WASM Runtime and synthetic mouse/text input in headless Chrome,
with a simulated Orca document host. It checks move, undo/redo, concurrent
external text merge, font and connector identities, save/reopen, text editing,
conflict and invalid-content save refusal, active text draft preservation,
unsupported-edit recovery, the import-history undo fence, no writeback on
reopen, and creating and reopening text from the blank template. The Orca test
kit separately tests `document.session` using Orca's
real frame-session implementation and a mock editor host. Neither test is a
real Orca filesystem save or an Axis test.

To reproduce the 800 × 775 editor-shot input investigation offline, using fresh
output directories and the login fixture above:

```sh
SHOT_EARLY=1 node plugins/axiom-orca/probe/shot-input-repro.mjs out/shot-early out/orca-web/sdk/web out/integration-196/login.axiom.json
node plugins/axiom-orca/probe/shot-input-repro.mjs out/shot-text-1x out/orca-web/sdk/web out/integration-196/login.axiom.json
SHOT_DPR=2 node plugins/axiom-orca/probe/shot-input-repro.mjs out/shot-text-2x out/orca-web/sdk/web out/integration-196/login.axiom.json
SHOT_SLOW=1 SHOT_DPR=2 SHOT_X=210 SHOT_Y=385 SHOT_EXPECT=shape SHOT_VERIFY_REVERT=1 node plugins/axiom-orca/probe/shot-input-repro.mjs out/shot-shape-2x out/orca-web/sdk/web out/integration-196/login.axiom.json
SHOT_SLOW=1 SHOT_RELOAD=1 node plugins/axiom-orca/probe/shot-input-repro.mjs out/shot-reload out/orca-web/sdk/web out/integration-196/login.axiom.json
```

The opening and slow cases deliberately delay import in the generated probe
copy. The opening case sends an equivalent external scene during import and
asserts that early input hits the busy veil without replacing the live board.
The ready cases wait for the same Chrome frame and loader, the editor's ready
status, an unobstructed canvas and a painted fixture pixel; a navigation
invalidates the wait. (65, 400) moves the separate text object, whereas
(210, 385) moves the first shape; connector endpoints remain unchanged. The
revert case also verifies that an actual outside reversion still replaces the
edited board. The full editor-browser probe checks that equivalent external
JSON preserves undo after an edit and exercises real outside changes. The
probe uses synthetic Chrome events and a simulated host save, so it does not
prove Orca input, keyboard shortcuts, filesystem persistence, or reopening.

For a future real-host run, wait for the same editor frame to show `Scene
ready` and its canvas to paint before interacting, then identify the intended
object from the actual frame dimensions and inspect the resulting on-disk
object ID and connector endpoints. Orca's [authoring documentation](https://github.com/stablyai/orca/blob/main/docs/reference/plugin-authoring.md)
states that `plugin shot --editor` loads the editor afresh and waits for a
document request or subscription and paint, rather than this editor-specific
readiness condition. A ready screenshot from an earlier shot therefore does
not establish readiness at the next act. A host-supported readiness
wait tied to the same frame, or a controlled manual run after visual readiness,
is needed for a reliable real-host result. Do not infer an editing failure
from an unchanged file when the input timing and target have not been observed.

For manual acceptance in a controlled Orca session: load the staged plugin,
open a disposable copy of `login.axiom.json`, wait for `Scene ready` and the
three nodes to appear, then drag inside the blue rectangle away from its label.
Save, close and reopen; compare the rectangle's transform and both connectors'
`start`/`end` bindings on disk. Separately edit text, undo, and test a clean
external change and an overlapping local/outside change; confirm the conflict
blocks save and preserves the outside file and copyable draft. Unload the
development folder after the test. This is a procedure, not a recorded pass.

On 2026-12-22, Orca desktop 1.4.317 loaded an earlier iteration of this plugin
in an isolated frame and opened and rendered the copied login fixture;
`out/integration-196/editor-window.png` records that initial real-host check.
The final staged plugin was subsequently opened in Orca 1.4.317 and rendered
the login fixture in `out/orca-real-retest/canvas.png`. A later `plugin shot
--act --in-place` attempt issued drag and save input but the copied file's hash
did not change; it did not verify editing or saving. The host requires its
window to be hidden or minimized for `--act`; real-host save/reopen and
external-file conflict protection remain unverified. The headless
test screenshot is under its output directory as `editor-browser.png`.
The local run is `out/editor-browser-final11/editor-browser.png`, with the
clean external replacement also captured as `external.png` in that directory.

The reused Web SDK reported `2.5.0.0`, revision
`1c7ab804ea350bda6ef9f622a8a8c05bc547529e`, `dirty=false`; its WASM SHA-256 is
`6901669eee9a9a48fcde30372c0341d112e0c9163004b48d4389dc48d59a8069`.
The #196 fixture SHA-256 is
`2606f0cf7109bf428f0166dc41e47367e0d7fdb59f37b58d2e61df06467ee4a4`.
The Semantic SDK resolved offline and the cached Web Skia SDK verified against
`r1-full-skia-sdk.lock.json`. An earlier real-frame SDK-only probe checked the
Noto Sans Latin ID `bd33d3f01e91dea357eb3d95bbcfd0f5` for imported and newly
created text; its screenshot is `out/integration-196/sdk-font-frame.png`.
Orca may report the SDK's `present begin` diagnostic log lines as screenshot
errors even when the displayed assertions succeed; inspect the image and logs.
