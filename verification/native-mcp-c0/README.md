# Native MCP C0 verification

These are test drivers, not runtime components. They exercise a real server over
stdio with two separate clients: a small Python standard-library JSON-RPC client
and the official TypeScript MCP SDK `Client` and `StdioClientTransport`. They
use the private tree only through an explicitly supplied path. Do not commit or
package that fixture, generated images, or the temporary output directory.

`probe.py` checks all 325 objects (309 shapes and 16 round strokes), revision
conflicts, a failing multi-change patch with zero writes, invalid render recovery,
100 alternating updates, and, when requested, first image plus 100 repeated PNG
renders. It verifies the first before/after PNG signatures, chunks, CRCs, zlib,
dimensions, RGBA scanline filters and nonuniform pixels; repeated images must
match the post-edit hash. P95 is nearest-rank. Times are end-to-end client
round trips on one machine, not product SLAs; first image includes process
startup, import, and validation. `wait4` gives the server process peak RSS;
it does not aggregate other processes. The TS file-draft server lacks
`render_draft`, so there is no corresponding TS image timing.

`sdk-client.mjs` uses a separately installed official MCP SDK and checks the
same four tools, revisions, idempotence and before/after full-fixture PNG when
`AXIOM_C0_FULL_FIXTURE` is set. Without it, the synthetic example tests the
three draft tools, including against `mock_server.py`. The mock only tests the
clients; it is not native integration evidence. `protocol_probe.py` checks
malformed, duplicate-key and over-8-MiB input followed by a valid request.

`offline_package.py` stages a local development package, creates and freshly
extracts a ZIP preserving framework symlinks, checks the SDK manifest hashes and
both strict signatures, and exercises all five existing CLI commands using the
real fixture. It tests that the sandbox denies network and child execution and
compares the pre/post render outputs. The locally ad hoc signed test package is
not a publication, notarized artifact or qualified SDK release.

Example for the integrated C0 executable, with all paths selected locally:

```sh
FIXTURE=/absolute/path/to/local-tree.json
SDK=/tmp/axiom-native-cf7/signed-sdk-install
MCP_SDK=/absolute/path/to/node_modules/@modelcontextprotocol/sdk
BIN=/absolute/path/to/integrated/axiom
python3 verification/native-mcp-c0/offline_package.py --sdk "$SDK" --binary "$BIN" --fixture "$FIXTURE" --output /tmp/axiom-c0-offline-new
PKG=/tmp/axiom-c0-offline-new/extracted/axiom-c0
PROFILE="(version 1)(allow default)(deny network*)(deny process-exec)(allow process-exec (literal \"$PKG/bin/axiom\"))"
python3 verification/native-mcp-c0/probe.py --fixture "$FIXTURE" --cwd /tmp/axiom-c0-offline-new --iterations 100 --render -- /usr/bin/sandbox-exec -p "$PROFILE" "$PKG/bin/axiom" mcp
python3 verification/native-mcp-c0/protocol_probe.py --cwd /tmp/axiom-c0-offline-new -- /usr/bin/sandbox-exec -p "$PROFILE" "$PKG/bin/axiom" mcp
AXIOM_C0_FULL_FIXTURE="$FIXTURE" node verification/native-mcp-c0/sdk-client.mjs "$MCP_SDK" tools/axiom-cli/examples/scene.json /usr/bin/sandbox-exec -p "$PROFILE" "$PKG/bin/axiom" mcp
```

On macOS `/tmp` can resolve to `/private/tmp`: the literal executable in the
sandbox profile must be the actual resolved path. The SDK framework is
development build 2.8.0.0 at e2a74e611669b8bd5e34c6d8173e77f91807a6de,
marked `NOT_QUALIFIED`. Runtime import constraints, synchronous cancellation,
platform-specific SDK ownership and persistence limitations remain as described
by the component contracts. Tests use Node and Python as external clients and
package drivers only; the native server is the sandboxed process.

The isolated integration is reproducible from `ba7f0a7dd31ebf1dcc96c6efab45e85c74686d06`
with B `d7d8b9e11b98e30992e1f8c9d442cba84c8913ca`, A
`edc3b3c26d751e3f25cb59ebb62dc08429c1ac56`, A follow-up
`8a69f22def8d1576a7ca774ebe11e5bf49b94c52`, and C
`2f33b9ae31c91c21776211845bf167df9eed9649`, in that order. The four commits
own disjoint files except that the A follow-up applies on top of A. B's CMake
instructions use the locked nlohmann-json 3.12.0 include directory and the
signed SDK installation above. D's own commit contains only this verification
directory and is not required to build the server.
