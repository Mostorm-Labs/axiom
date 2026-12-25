# W8 drawing interpreter verification

Baseline and matching SDK: `a2404742aac8c41001c6814a820cdb3196340298`.
The W8 implementation changes only the independent consumer, example and tests;
it does not change SDK, Runtime, W6 or W7. The Web SDK used here was copied
into this worktree from the W6 verified build, not modified in place. Its WASM
SHA-256 is `dd029264d2d220b2075f26652a0ae89eab0bf51d5cc7f9f501ae189494f95a13`;
the browser test also checks its `readBuildInfo` source revision and clean
state. Semantic Store offline resolution passed with the locked Web runtime.

Reproduce from this worktree using a complete matching SDK build and Chrome:

```sh
node --test verification/w8-drawing-sandbox/sandbox.test.mjs
AXIOM_W8_WEB_SDK="$PWD/out/w8-baseline-web-sdk" node --test verification/w8-drawing-sandbox/browser.test.mjs
```

On macOS arm64, Node 22 and isolated Chrome 159.0.8154.113, the six unit tests
and real-browser test pass. The browser test uses public W1 command calls and
the real Web Runtime: it creates two parameterized shapes, moves them in a
batch, reads them back, produces a PNG, and saves a non-overwriting temporary
AXMB copy and reopens it. It checks separate-target denial and a grant revoked
between read and write. A real two-item patch commits the first item and
returns a failed second item (`REJECTED`, `unknown`, `remainingFrom: 2`), and
the script stops; readback confirms the prefix. A wrapper deliberately discards
the reply after an actual committed write and reports unknown; exactly one
write is sent and a fresh read confirms it. This is fault injection, not a
real network disconnect.

The retained W6 Axis Web fixture is opened with its explicitly supplied font
resources. Because its image and sticky are outside Scene JSON's subset, the
sandbox read stops; a host-owned non-overwriting copy is captured and reopened,
and all three resource IDs and hashes match. No script gets file or network
access. The host test's loopback server, fixture resource resolver and temp
storage are trusted verification infrastructure, not script instructions.

The unit tests additionally cover whole-program structural rejection, input,
node, expansion, step and patch limits, parameter resolution, consumed basis,
partial and unknown results, no automatic retry, and the translation-only
layout adapter output checks. The W7 adapter sample is tested with a fake
planner matching its announced shape; it is not evidence of actual W7/W8 or
W9 integration, nested hierarchy support, W5 managed in-place save, Windows,
or a real transport loss. W6's documented exclusive-owner, resources and
external-file restrictions remain in effect. No OS-level CPU or wall-clock
isolation is claimed.
