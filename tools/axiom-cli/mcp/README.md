# Native MCP stdio

This private CLI protocol adapter uses the existing locked nlohmann-json 3.12.0
and the synchronous tool owner. It does not expose an SDK API or create a
second document owner. The caller supplies `Tools` callbacks and calls
`axiom::mcp::serve_stdio(input, output, tools)` on the SDK owner thread. The
tool list callback returns an MCP Tool array; the call callback returns an MCP
CallToolResult. Tool-level failures belong in a result with `isError`; thrown
exceptions become JSON-RPC internal errors. Callbacks must not write to stdout.

The wire is UTF-8 newline-delimited JSON-RPC 2.0. It supports initialization,
version negotiation (2024-11-05, 2025-03-26 and 2025-06-18, with 2025-06-18
offered for unknown versions), initialized notification, ping, tools/list and
tools/call. No batch, resources, prompts, or server-initiated requests are
implemented. Initialization must complete before tool requests. Input frames
are limited to 8 MiB, JSON nesting to 64, and serialized responses to 16 MiB;
an oversized input is drained through its newline before processing continues,
and is rejected before any tool runs. Output is serialized into a bounded
16 MiB staging buffer before any bytes of the frame are written; the limit
counts escaped UTF-8 JSON bytes, excluding the terminating newline. Oversized
output is discarded and replaced by a JSON-RPC error, then processing continues.
The cap does not bound the JSON result already allocated by a callback, its
temporary allocations, or total process memory; the buffer's allocator may
reserve more than its logical contents. Duplicate keys and malformed JSON are rejected. An
unterminated final JSON value at EOF is accepted. Each response is flushed.

A tool may already have changed state when its response is oversized, invalid,
or throws. Those errors explicitly say to inspect state before retrying; they do
not assert rollback or commit. A client must re-query the draft/revision or
otherwise reconcile the outcome before deciding whether to retry a mutation.
If output itself fails or the process exits, no error response can be promised,
and a pending tool's outcome is likewise unknown. The callback interface and
native owner-thread execution are unchanged.

The server serializes input and execution on one thread, preserving the native
SDK's thread ownership. It accepts cancellation notifications without a reply,
but cannot read them while a tool callback is running and cannot preempt a
native operation or promise a time limit. Cancellation arriving after completion
has no effect; it is not a rollback guarantee. A client that needs a hard time
limit must manage the server process and treat an interrupted mutation outcome
as unknown. No child process or network is started by this adapter.

## Dependency decision

The community [jesspig C++ SDK](https://github.com/jesspig/modelcontextprotocol-cpp-sdk)
offers a broader transport/protocol stack, with static components and
[additional dependencies](https://jesspig.github.io/modelcontextprotocol-cpp-sdk/en/start/installation.html)
including re2 and rapidyaml. [cpp-mcp](https://github.com/hkr04/cpp-mcp)
offers a lightweight C++ implementation but also targets broader transports.
Neither is a repository-locked dependency. For this bounded stdio-only C0,
the small adapter reuses the existing JSON dependency and keeps SDK threading
explicit; it requires ongoing protocol and interoperability verification as
MCP evolves. Framing and lifecycle follow the
[2025-06-18 transport](https://modelcontextprotocol.io/specification/2025-06-18/basic/transports)
and [lifecycle](https://modelcontextprotocol.io/specification/2025-06-18/basic/lifecycle)
specifications, with the stated subset and limits.

## Standalone mock verification

With `JSON_INCLUDE` set to the locked nlohmann-json single_include directory:

```sh
c++ -std=c++20 -Wall -Wextra -pedantic -I"$JSON_INCLUDE" \
  tools/axiom-cli/mcp/stdio.cpp tools/axiom-cli/mcp/test_stdio.cpp \
  -o /tmp/axiom-mcp-protocol-test
/tmp/axiom-mcp-protocol-test
```

These are in-process mock transcripts, not a substitute for actual client or
native SDK integration tests.

## Client and Runtime ownership

Each stdio process is one client connection. It owns its draft and revision;
revision tokens from another process are rejected. Requests and Native ABI
calls run serially on the process owner thread. There is no remote access or
shared registry of client sessions. A connection retains at most one headless
render Runtime, only while its scene and asset root still match. A new board,
changed scene or Runtime error discards it. Output dimensions are limited to
4096 by 4096 pixels and 16,777,216 pixels in total for MCP draft rendering.

A render result's `revision` is the draft's opaque revision. Its
`runtimeGeneration` is a decimal string read from the current transient
headless Runtime; it is scoped to that Runtime and is neither a draft revision
nor a persistence or commit receipt. It can change when that Runtime is
recreated and must not be used to access another connection. The SDK owns
Runtime mutation and generation; the draft remains the owner of Scene JSON.
Closing a connection releases its Runtime on the owner thread.
