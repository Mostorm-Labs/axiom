# Trusted Live loopback qualification harness

This is a test fixture, not an installed server. `trusted_host.cpp` listens only
on an ephemeral IPv4 loopback port and owns a Registry and the private trusted
transport. Its stdin is a test-only control channel, including grant revocation;
it has no authentication and must not be exposed to a product or real device.
The Node test starts it with temporary self-signed certificates and a fresh
Chrome profile. It serves the specified assembled Web SDK and the exact Agent
module, and tears down the temporary listener and credentials after the test.

The PR 210 Agent implements loopback `axiom-live/1`, not trusted transport. A
**test-only Node bridge** terminates that local WebSocket, checks the expected
session and board, changes only the registration protocol and removes its
test token, and connects a second WebSocket using mTLS, its paired temporary
client certificate and the pinned temporary server certificate. Scene requests
and responses are forwarded without transformation. Therefore the Web Runtime,
Registry, and TLS transport are real, but the identity enrollment, native
device client and end-to-end browser-to-mTLS channel are not being qualified.
No Node dependency is introduced into the server or the offline package.

With an isolated source tree containing 80's Registry/frames/upgrade and 82's
trusted modules, the locked nlohmann-json 3.12.0 headers, and the test OpenSSL:

```sh
clang++ -std=c++20 -Wall -Wextra -Werror -pedantic \
  -I"$JSON_INCLUDE" -I"$OPENSSL_ROOT/include" \
  verification/native-mcp-c2/trusted_host.cpp \
  tools/axiom-cli/mcp/{trust,trusted_live,trusted_websocket}.cpp \
  tools/axiom-cli/live/{registry,ws_frames,ws_handshake}.cpp \
  -L"$OPENSSL_ROOT/lib" -Wl,-rpath,"$OPENSSL_ROOT/lib" -lssl -lcrypto -pthread \
  -o /tmp/axiom-trusted-web-host
AXIOM_P0_WEB_SDK=/absolute/matching/web/sdk \
AXIOM_P0_AGENT_PATH=/absolute/pr210-agent.mjs \
AXIOM_TRUSTED_TEST_HOST=/tmp/axiom-trusted-web-host \
AXIOM_WS_PACKAGE=/absolute/test-only/node_modules/ws \
AXIOM_OPENSSL="$OPENSSL_ROOT/bin/openssl" \
node verification/native-mcp-c2/real_web_trust.mjs
```

Use the version locked by `verification/mcp-p0-e2e/rpc/package-lock.json` for
the test-only `ws` package. `AXIOM_TEST_MOCK=1` marks a test run using a mock
Runtime and is not real Web/WASM evidence. The test imports and patches two
separate SDK documents, checks their readback and PNG pixels, revokes one board,
and cuts a connection during a held write to verify unknown outcome and fresh
read after reconnect. It is not a real-device or remote network test.

`tools/axiom-cli/mcp/trusted_optional.cmake` is an opt-in integration candidate
for the owner of the CLI's public CMake. It defaults off and does not install
the target. When enabled it requires an explicit OpenSSL root containing its
license, exact version 3.6.4 and caller-specified SHA-256 values for both shared
libraries, and rejects files outside that root. This is a build-time gate, not
an accepted platform artifact lock, packaging workflow or permission to enable
remote access. A release still needs per-platform artifact provenance and lock,
license/notice and shared-library/provider packaging, loader path and clean-host
tests. The existing C1 package remains independent of OpenSSL.

## Local evidence

On macOS arm64, the isolated test ran successfully against Chrome
`159.0.8154.113` and the matching Web SDK build reporting `2.7.0.0`, revision
`a90f035ed696230586d86877fb2845225992279f`, `dirty=false`. The Web SDK is a
local unqualified build. Its `internal/axiom.wasm` SHA-256 was
`45708b14a5f9d05519fe13922d84f1894629f73f82a4f2247e5706fd27af171f`, facade
`axiom.mjs` was `de02cb9d08d813900bad7142b775f781799cd77302340baa5b323b13919af9d2`,
and declarations were `ee578ea5fa5ea0428800c355f88d392570cb421710f72bac545dfc4ef1f09b4e`.
The Agent was extracted from PR 210 revision
`4a79a7922decfc804553915eaea5e818b4ca4e8c`; its SHA-256 was
`0aa2022856390671ae83e9b9bb8a252dd783076820ebdf46abc86242f12df43c`.

Both real documents were imported and patched through the native Registry and
mutual TLS bridge, read back at the expected position, and exported PNGs that
decoded to the reported dimensions and contained colored pixels. One board was
revoked while the other remained readable. A held write on the second board was
disconnected, returned `LIVE_WRITE_OUTCOME_UNKNOWN`, applied once after release,
and was observed by a fresh read on a new connection; the old target was denied.
This does not establish the result of an arbitrary interrupted write or authorize
automatic retry. The TLS test host and adapter used OpenSSL 3.6.4 from the local
Homebrew installation; they are not release artifacts.
