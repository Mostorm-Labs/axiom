# W0 local verification, 2026-12-24

Contract `0.1.0`; input baseline `7281cb8f928b911a3c718a0b2768ee84a65cbe90`.
Orca item 77 records its C1 file tools as integrated via `c5cde8879`, which is
an ancestor of that baseline. Four additional C1 commits were absent from its
ancestry and were cherry-picked in the requested order.

Native verification used macOS arm64 with the existing ad-hoc signed,
unqualified development Native SDK `2.8.0.0`, SDK source revision
`e2a74e611669b8bd5e34c6d8173e77f91807a6de`, and the repository-locked
nlohmann-json 3.12.0 headers. This is not a release qualification or a claim
that the SDK was built from the W0 revision. The build command used:

```sh
cmake -S tools/axiom-cli -B /tmp/axiom-w0-build \
  -DAXIOM_JSON_INCLUDE_DIR=/Users/qing/orca/workspaces/axiom/axiom-cli-design/.deps/nlohmann-json/single_include \
  -DAXIOM_NATIVE_SDK=/tmp/axiom-native-cf7/signed-sdk-install
cmake --build /tmp/axiom-w0-build -j 4
ctest --test-dir /tmp/axiom-w0-build --output-on-failure
python3 tools/axiom-cli/test_package_signatures.py /tmp/axiom-native-cf7/signed-sdk-install /tmp/axiom-w0-build/axiom
python3 tools/command-contract/generate.py --check
```

Results: 10/10 CTest tests and 7/7 packaging/signature tests passed; generation
check passed. CTest includes real C1 stdio/vector/file/CLI and Native SDK calls;
the render-session isolation test uses a simulated C ABI. The seven package
tests use a disposable signed SDK fixture, including bad signatures and missing
notices; the offline package test does not establish notarization.

For Live, copied the unchanged MCP/Agent sources into an isolated temporary
directory and installed locked public Node test dependencies from npm's local
cache. The temporary SDK dependency was an existing 2.6.0 package solely to
compile the tests; the Live Controller is simulated and this is not a matched
Web SDK/WASM test. Node 22.14.0 commands, from the temporary MCP copy:

```sh
npm run build
node --experimental-strip-types --test test/live-rpc.test.ts test/live-mcp.test.ts test/live-ab-contract.mjs
node --test test/command-contract.test.mjs
/tmp/axiom-w0-node/node_modules/.bin/tsc --strict --noEmit --skipLibCheck verification/command-contract/types.ts
```

The last command was run from the repository root. Fourteen existing Live tests
and the shared-vector Live test passed, as did the TypeScript compile-time
test. Those tests use the real P0 server/Agent and loopback transport with a
simulated Controller, including unknown write and a synthetic partial result;
they do not prove a real Runtime partial commit, C2 behavior, Windows, or Axis
durability. C1 real process tests establish draft success, invalid arguments,
denied file access, stale revision, conflict, per-item statuses and isolation.
The shared Live vector establishes capability rejection and a successful prefix
followed by an unknown item and a mandatory fresh read. See the contract README
for untested adapters, the wider MCP input schemas and W1 follow-up.
