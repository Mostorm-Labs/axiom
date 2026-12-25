# W5 local Headless handoff verification

W4 baseline: `a90d1514c7e544c2c33c4e5cbc2f61b1885fb012`.
The tested W5 implementation and tests are at
`08ce46e01c76c94dbc4ed3e50df5bc7399c77812`; this report is a subsequent
documentation-only commit. No branch was pushed and no PR or publication was
created. The staged W5 implementation includes `8ffc8bba` (Native offscreen
foundation), `63f8bc7b` (initial Snapshot/resource probe), `d0258282` (opt-in
macOS development signing), `ce6eab4d` (private Controller adapter),
`1f46b54c` (exclusive owner), and `17e43f51` (durable handoff/service).

## Matched local artifacts

The Web/WASM and Native development SDKs were both built from the clean tested
revision above as SDK **2.9.0.0**, Build 0. The Native install manifest records
macOS arm64, that revision, `dirty: false`, ad hoc signing, and
`NOT_QUALIFIED`. Semantic SDK v2 release set
`14e3d492c9b7f9705dcb89df8dd3f8abbddb7d1bc026bf3084de45bdc317d5ea`
was resolved through the Store and resolved a second time offline for each
target. Skia came from `r1-full-skia-sdk.lock.json`; no Semantic or Skia source
rebuild was used. Emscripten was 6.0.6. Tests ran on macOS 27.2.1 arm64 with
Node 22.14.0, npm 10.9.2, Chrome 159.0.8154.113 and MCP SDK 1.32.3.

| Artifact | SHA-256 |
| --- | --- |
| Web `axiom.mjs` | `277bc719e1685cf0263d6b9ce103e731b195e9aea889b8d99f84619a50625648` |
| Web `axiom.wasm` | `504bc9c18b798f91967255846ff8db535d044cd14e8eed2228565cc748743c6e` |
| Native signed framework binary | `137bed2d52aa80db3691dccd0001f28cccbd512489583d24a7ead0cebbf93ee9` |
| MCP 0.5.0 tarball | `7fa4e532295b4e42e08a879102a88668054670e8b8907a97f39cb0f7f4258c4f` |
| Web 2.9.0 npm tarball | `aa32ddbedd4743f8faa32c58eba0b99a06a8189dbed90d6a0760f0317b1957ec` |

The Native SDK was built with `tools/release/build_native_sdk.py`; strict
`codesign` verification passed, its two new C exports were present, and the
install contained no standalone archives or private `canvas` headers. A C
consumer exercised actual headless creation, owner-thread/foreign-handle
rejection, shape readback, PNG output and image import. A separate C ABI
consumer captured a Snapshot, closed the first Session, restored another and
republished/compared the image bytes. The managed signing tests passed 4/4.

## Real local integration

- Actual Chrome/WASM wrote a shape and imported a font resource through the
  SDK. The trusted test host stopped the browser Agent, fenced input and SDK
  writes, captured the full Snapshot and resource, awaited Controller close,
  then closed the Chrome process. A real MCP client continued through the W4
  loopback Gateway and a real Native Headless Runtime, read, patched and
  exported a PNG. A separate service OS process was stopped and restarted;
  the new process restored the document and resource from its private store.
  After reverse handoff, a fresh Chrome process reopened the checkpoint and
  matched the Scene semantics and the exact font resource SHA-256
  `574ab04d4598e048edf2c4f579664ff9865a8db729fd0db01a774cc9e9b38247`.
  Old Controller/target/basis values were rejected.
- Two actual Headless documents behind one Gateway were isolated by their
  MCP session and target grants; a client could not list or read the other
  board, could not use its basis, and revoking one board did not affect the
  other. A separate real MCP test covered competing reads/writes and a
  read-only grant. Durable service revocation survived process restart; only a
  new explicit trusted grant restarted the Agent.
- To make unknown outcomes reproducible, tests deliberately held an Agent
  response *after* an actual commit, then closed the browser or disconnected
  or revoked the socket. MCP reported `LIVE_WRITE_OUTCOME_UNKNOWN`, the
  resulting state was read after reconnect, and the write count remained one.
  A separate injected lost response after a real Native commit left the
  pre-dispatch `pending` marker on disk; a new owner refused to resume or
  replay it. A service test separately seeded that marker and verified that
  a fresh service refused startup and left it unchanged. This is an injected
  timing window, not an uncontrolled network outage or power-loss test.
- A real image-resource document survived the on-disk checkpoint and Native
  owner-process restart, and its resource bytes were compared after restoring
  another Runtime. Scene JSON correctly rejected that unsupported image
  document; PNG and full Snapshot/resource custody remained available. A
  missing resource and corrupted resource bytes were explicitly rejected.

The W5 real Native/MCP suite passed 10/10, and the separate Chrome/WASM handoff
test passed 1/1. Existing W4 real browser and loopback HTTPS/WSS regressions
passed 2/2 with the matching Web artifact. MCP package tests passed 29/29 and
Live contract tests 6/6; Web CLI/WebMCP/W0 contract tests passed 8/8, command
contract generation was consistent, and the Runtime boundary checker passed
127 contracts. The JS SDK error contract and 31 pointer-input tests passed.
Version, signing and MCP package-verifier tests passed 13/13.
The tarballs were verified and installed with the matching Web SDK in a fresh
outside-checkout npm consumer; root JS exports and TypeScript declarations
resolved. These temporary tarballs were not published. The private SDK registry
was unavailable locally, so the MCP test build used locked public dependencies
in an isolated prefix and a local matching SDK source link.

## Reproduction and limits

The complete build and test commands, trusted stdin service example and host
contract are in [`packages/axiom-mcp/headless/README.md`](../../packages/axiom-mcp/headless/README.md).
Tests use synthetic data, isolated temporary directories and browser profiles,
and loopback listeners; they do not touch P1 or user documents. The service is
an opt-in **source-profile local candidate**, not an npm export, deployed
service, or production security/availability certification. The store is one
authorized document per private POSIX directory, with a 32 MiB combined
Snapshot/resource bound; it does not provide encryption, an Operation journal,
History restore, multi-host coordination or cloud sync. A browser crash without
controlled close and an unknown write leave a fenced state requiring manual
reconciliation. Its lock excludes competing cooperating processes, not hostile
processes under the same OS account.

Only macOS arm64 and headless Chrome/WebGL2 with SwiftShader were exercised for W5. W4 TLS was retested on
loopback with an isolated test certificate; W5 did not test LAN, production
TLS, OAuth, physical input, Windows, Linux, mobile, other browsers, power loss,
or CI. The accepted artifacts are local Build 0 development artifacts, not a
release. Integrated revision validation, applicable CI and PR/merge/cleanup
remain with item 92.
