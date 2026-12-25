# W0 command contract 0.1.0

This is a versioned integration candidate, not a new SDK ABI, Runtime command,
semantic schema, or claim that C2 is finished. `contract.json` owns the command
inventory, parameter shapes and descriptions; run `python3
tools/command-contract/generate.py` after editing it and use `--check` to reject
out-of-date C++, TypeScript, JSON Schema, MCP and skill/help projections. The
request schema's `$defs` are named for commands; the result definitions capture
the draft and incremental Live patch shapes. Scene content must also satisfy
`sdk/api/scene-json.schema.json` and the matching SDK's semantic validation.
The generated C++ types are owning local values, not public DLL ABI. Branded TS
tokens prevent accidental substitution at compile time, not hostile inputs.
This W0 projection does not wire these types or schemas into production handlers.

| Concern | Existing owner and W0 mapping |
| --- | --- |
| Draft | Native `axiom::cli::draft::Tools` owns each connection's in-memory draft and revision; `core::validate_scene` and `core::patch_scene` are the reusable file/scene core. File mode uses a startup grant, fixed source/output names, and no replacement. |
| Runtime Live | `packages/axiom-live-protocol/contract.md` maps target to `{sessionId,canvasId,connectionId}` and `live_*` to `scene.*`; the SDK Runtime owns basis validation, commits and Scene import/patch. `live_patch_atomic` requires `scene.patchAtomic`, has no incremental fallback, and supports a narrower shape subset. |
| Session and rights | Registration chooses an explicitly granted host board. P0 checks local token/origin and read-only policy; P1 pairing separately binds authenticated device, per-board grant and current route, rechecks each dispatch, and fences revocation. Names and target IDs alone grant no permission. |
| Native C2 | Published registry interface `59b68ca8647bdb87a77dfc4db587e9ddd323e22c:tools/axiom-cli/live/registry.hpp` accepts host-derived connection identity and registration, exposes target/session/select/call, rechecks policy, has one in-flight call and no retry. This is an interface snapshot, not a dependency on C2's unfinished implementation. |
| P1 | `0ba58f81882d5a0d525ce0124838632961c0aa48:demos/react-native/live-windows/PAIRING-CONTRACT.md` is a candidate pairing policy; verified credential identity, explicit board grant and connection fencing are separate from Runtime basis. The branch evidence does not qualify a remote production security boundary. |

Draft `patch_board` validates a candidate then swaps the draft atomically;
its `results` are per item and its revision is scoped to that draft connection.
The incremental Live import/patch validates first but can commit independent
operations: inspect `results`, `failed` and `remainingFrom`. A dispatched write
consumes the full read basis. Foreign, stale or missing tokens must not be
reconstructed. After an unknown outcome, reconnect/reselect if necessary, read
the actual state and reconcile deliberately; never blindly replay. A read does
not prove an earlier operation has stopped. Runtime commit does not establish
presentation, local durability or cloud acknowledgement. Process termination
or timeout also makes an in-flight file publication uncertain; inspect output.

## Known adapter gaps and platform boundaries

- C1 advertises `patch_board.changes.items: {}` but checks object structure at
  execution; W0's request schema is stricter. Live P0's MCP adapter advertises
  `z.any()` for basis and scene; W0 specifies objects. W1 must reconcile these
  differences through compatibility review, not silently claim equivalence.
  MCP descriptor consistency checks cover the actual C1 descriptor and P0
  tool names/descriptions/method names; they do not prove P0 input schemas.
- Generated help is a reference, not a new `--help` option. Existing CLI
  `scene` arguments and exit codes remain in `tools/axiom-cli/README.md`.
  The native MCP `render_draft` returns an isolated PNG and draft revision plus
  Runtime generation; Live screenshot has its own target and SDK generation.
- C1 native package and real Runtime evidence here is macOS only. SDK-less CLI
  patch is a value transform and render is unavailable. P0 loopback uses an
  exact origin/token; P1 Windows device trust and remote transport have separate
  qualification gates. This contract does not imply Android, iOS, Windows or
  remote availability. Capability advertisement must be checked per target.
- C2's eventual exact registration/response and capability projections may
  differ; compare the completed C2 public contract before W1 integration. The
  result schemas do not define every Scene object, atomic commit, transport
  error or export payload; use the existing SDK and protocol authorities.

## Verification and W1 handoff

`verification/command-contract/cases.json` is the shared versioned vector set.
`test_contract.py <native-cli>` replays the draft cases through a real C1 MCP
stdio process and compares its advertised descriptors. The Live vector is
consumed by `packages/axiom-mcp/test/command-contract.test.mjs` against the real
P0 registry and WebSocket transport with a simulated Agent result, including a
successful prefix, unknown failed item, missing capability and no blind retry.
The corpus's `liveExpectations` points to complementary existing tests and does
not imply those tests run just by reading the file. `ctest` includes generation,
C++ projection and C1 vectors when the Native SDK is configured. The existing
MCP Live tests use a simulated Controller; none establishes real C2, a Windows
transport, actual Runtime partial commit or durable persistence.

For W1, consume the generated request schema and shared vectors at adapter
boundaries, compare against the final C2 route and P1 grants, then integrate
one owner at a time. Preserve C1 compatibility, complete result/error schemas,
exercise real exported SDK calls with matching SDK artifacts and qualify each
target. Do not treat W0 generated DTOs as a new public API by themselves.

## Shared adapters and failure boundaries

The generated native draft descriptors and TypeScript descriptions are built
from `contract.json`; `generate.py --check` checks both. TypeScript MCP keeps
its Zod input schemas and MCP SDK validation, while native MCP checks arguments
at invocation. In particular, a TypeScript schema rejection is an MCP SDK
invalid-parameters tool error, and native draft uses `INVALID_ARGUMENTS`; do
not parse their human-readable messages as a common code. Existing Live route
codes and authorization checks remain owned by each route.

The TypeScript file adapter returns `INVALID_JSON` for malformed JSON or
invalid UTF-8 and `DUPLICATE_KEY` for repeated object keys, as native does.
`FILE_READ_ERROR`, `FILE_TOO_LARGE`, `INVALID_FILE`,
`AUTHORIZED_DIRECTORY_CHANGED`, `OUTPUT_EXISTS`, and `FILE_WRITE_ERROR`
identify the applicable failure without exposing helper tracebacks or paths.
`FILE_WRITE_OUTCOME_UNKNOWN` means a create may have published its name;
inspect the authorized directory and reconcile before deciding on a new write.
A lost MCP response has the same uncertainty regardless of adapter. These
codes do not establish persistence or change the host's file grant.
