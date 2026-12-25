# W11 command adapter verification

`compare.py` runs one Scene fixture through the native CLI, native draft MCP
and TypeScript draft MCP in independent directories. It checks shared tool
descriptions, disabled-stroke value preservation in drafts, readback, stale
revision, invalid arguments, exclusive output, malformed UTF-8 and duplicate
JSON keys. Native alone advertises draft rendering. It does not claim that a
Scene draft is a Runtime document or that an AXMB project is Scene JSON.

`file_outcome_test.py` injects an error in helper cleanup after publication and
checks that the output exists while the result is `FILE_WRITE_OUTCOME_UNKNOWN`.
It is fault injection, not a power-loss or filesystem durability test.

`verification/web-commands/browser.test.mjs` uses a matching built Web SDK and
WASM, and checks that disabled stroke values are not retained in canonical
state, that a second import with different disabled values is idempotent, and
that explicitly enabling a stroke restores the requested values. It also covers
a Runtime committed prefix and a deliberately lost write response. The
shared Live vectors separately exercise a simulated Agent and missing capability;
they do not qualify a Windows ABI or remote transport.

Example after building the matching native SDK and CLI and the TypeScript
server with their documented dependencies:

```sh
python3 tools/command-contract/generate.py --check
python3 verification/w11-contracts/compare.py "$AXIOM_CLI" "$AXIOM_MCP_SERVER"
python3 verification/w11-contracts/file_outcome_test.py
python3 verification/w10a-capabilities/format_boundary.py \
  --binary "$AXIOM_CLI" --server "$AXIOM_MCP_SERVER" \
  --fixture verification/w6-project/fixtures/axis-web.axiom
node --test packages/axiom-mcp/test/command-contract.test.mjs verification/web-commands/contract.test.mjs
AXIOM_W1_WEB_SDK="$AXIOM_WEB_SDK" node --test --test-force-exit verification/web-commands/browser.test.mjs
```

The MCP SDK validates TypeScript tool input before handler execution and emits
its own invalid-parameters result; native uses its existing `INVALID_ARGUMENTS`
code. Both check the shared draft arguments before requiring an open board;
valid arguments without a board still return `NO_OPEN_BOARD`. The TypeScript
message begins `MCP error -32602: Input validation error:`. Capability, route
and permission checks remain per entry and per grant.
A partial result or unknown dispatched write requires deliberate reconciliation;
none of these tests equates admission, Runtime commit, presentation, local
durability or cloud acknowledgement.
