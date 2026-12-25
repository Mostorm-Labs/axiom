# W16 batch transaction verification

The Runtime owns operation admission, canonical commits, history and the
bounded receipt table. A group supports root shape insertions and transforms;
unsupported Scene operations are not silently rewritten as grouped operations.
Each accepted batch is one atomic Runtime intent. Multiple accepted batches
share one history unit while unrelated intervening edits remain independently
undoable. Conflicting edits or dependent remote children/connectors can reject
an append or undo without applying part of it. Preview returns value-only
predicted matrices, not pixels, and does not publish an Operation or receipt.

Incremental Scene import/patch is a separate API: each item is a commit and
cooperative cancellation is observed between items. Its result reports the
known prefix and a rejected or unknown item. Group receipts are retained only
for the life of the Runtime; the MCP mapping additionally belongs to one live
client session and authorization epoch. After a lost response, let the old
request settle or disconnect, select the current target, read a fresh basis and
query the group. Do not blindly replay. These tests do not claim crash-durable
receipts, local durability, network acknowledgement or physical input coverage.

Build SDKs from this same checkout using the locked Semantic and Skia packages;
set the absolute build paths before running the tests. The tests fail rather
than skip when those paths are missing. Use a private temporary directory and
an isolated browser profile; do not point them at another task's build.

```sh
export AXIOM_W16_NATIVE_SDK="$PWD/out/w16-native-sdk"
export AXIOM_W16_WEB_SDK="$PWD/out/w16-web-build/sdk/web"
export AXIOM_W1_WEB_SDK="$AXIOM_W16_WEB_SDK"
export TMPDIR="$PWD/out/w16-tmp"
node --test verification/sdk_controller/controller_test.mjs \
  verification/sdk_controller/transport_test.mjs verification/sdk_js/scene_json_validation_test.mjs \
  packages/axiom-live/test/agent.test.mjs verification/w16-batch/intent-mcp.test.mjs
node --test verification/w16-batch/native-controller.test.mjs packages/axiom-mcp/test/w16-native-gateway.test.mjs
node --test --test-concurrency=1 verification/w16-batch/group-browser.test.mjs \
  verification/w16-batch/cancel-browser.test.mjs packages/axiom-mcp/test/w16-gateway-browser.test.mjs \
  verification/web-cli/browser.test.mjs
ctest --test-dir out/w16-native-build -R '^fc04\.d07\.' --output-on-failure
out/w16-native-build/axiom_w16_native_session
python3 tools/command-contract/generate.py --check
```

The native gateway test restores a real checkpoint, intercepts one result only
after the Runtime write has completed, drops the connection, and verifies the
committed receipt after reconnect without dispatching a second write. It also
checks client isolation and authorization regrant fencing. The Web tests use
matching JavaScript and WASM, synthetic input and short-lived local listeners.
