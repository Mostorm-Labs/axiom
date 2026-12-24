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

## C1 regression drivers

`file_cycles.py` starts a new sandboxed server per round because `save_as`
is exclusive. With a synthetic fixture containing a visible shape, it opens a
file in a Chinese-named authorized directory, checks the source version, edits
and reads the draft, renders, saves under a distinct authorized name, and checks the saved JSON
through the existing CLI. It also checks stale revisions, a changed source,
failed open preserving the old draft, overwrite refusal, source immutability,
and the network and child-execution sandbox. MCP file basenames currently accept
ASCII names ending in `.axiom.json`; the Chinese CLI filename test above is a
separate path. It reports per-operation P95,
first image since each launch and the largest individual process peak RSS.

`resident_cycles.py` uses one server for all rounds. It times every single-object
patch, full read, render after the edit, and immediately repeated unchanged
render; compares images and revisions; and then switches to an empty board and
back to the original. The switch checks decoded pixel hashes and revision
staleness, not just PNG container bytes. It records runtime generation pairs if
the server supplies them. Initial import and first image include cold process
startup; later timings are resident round trips. RSS is one process high-water
mark, not a leak test. The two drivers measure different workflows, and these
end-to-end numbers are not SLAs or proof of a specific cache implementation.

```sh
python3 verification/native-mcp-c0/file_cycles.py --binary "$PKG/bin/axiom" \
  --fixture tools/axiom-cli/examples/scene.json --iterations 100
python3 verification/native-mcp-c0/resident_cycles.py --fixture "$FIXTURE" \
  --cwd /tmp/axiom-c1-tests --iterations 100 -- \
  /usr/bin/sandbox-exec -p "$PROFILE" "$PKG/bin/axiom" mcp
```

The resident fixture must render with visible, nonuniform pixels at the chosen
bounds and change after translating its first object. Pass `--bounds L T R B`
before `--` to select integral dimensions; the default is 1300 by 1300. Its
server command is supplied by the caller, so use the verified offline sandbox
profile above for offline evidence. Neither driver packages fixtures or reports
their contents. Running a driver against the C0 server is driver validation,
not C1 integration evidence.

`sdk-file-client.mjs` uses the separately installed official MCP SDK to call all
nine tools against the real packaged server, including creation, source query,
Chinese text readback, source-version comparison, preview and exclusive save.
`isolation_probe.py` starts two independent server processes, rejects a foreign
revision, kills and reaps one process, and verifies the other still owns its
draft. It queues cancellation and a patch behind a render, observes a local
timeout without resending, then drains the original responses and reconciles
state. The forced kill is immediate, so it does not establish that the render
callback had begun before termination. The stdio unit test additionally checks
that cancellation already queued during a synchronous callback is not read
until that callback returns.

```sh
node verification/native-mcp-c0/sdk-file-client.mjs "$MCP_SDK" \
  tools/axiom-cli/examples/scene.json "$PKG/bin/axiom"
python3 verification/native-mcp-c0/isolation_probe.py \
  --fixture tools/axiom-cli/examples/scene.json -- \
  /usr/bin/sandbox-exec -p "$PROFILE" "$PKG/bin/axiom" mcp
```
