# Private trust building block

This code is an isolated candidate, not an enabled remote service or SDK API.
It opens no listening socket, performs no discovery and stores no user settings.
The existing CLI does not link it. The candidate adapts the 80 Registry and its
bounded WebSocket framing to mTLS, but must stay disabled until actual device
authorization, product integration, and release dependency qualification exist.

The host independently verifies the device identity and obtains explicit
operator consent before passing one PEM leaf certificate to `pair`. A device
cannot be inferred from a certificate supplied by the remote peer. The
certificate is an exact SHA-256 certificate pin, unique across paired devices,
and must be currently valid and not a CA. Each board starts denied; a host
explicitly grants read and/or write. The certificate and grants live in memory
only. `rotate` requires a new operator-approved leaf, keeps the existing board
grants, and invalidates connections under the previous leaf. Revoking a device
invalidates its connections and grants; pairing it again requires new grants.

`accept` performs a blocking OpenSSL mutual TLS handshake on an already accepted
socket; it owns neither the socket nor the listener. The host must limit socket
timeouts, handshakes, message size, and concurrent connections. The server
certificate and private key are supplied by the host; it must ensure the peer
independently pins and verifies the server certificate. This module does not
provide client code or a device identity enrollment protocol. The private key
must be protected by the host, and encrypted keys requiring interactive input
are rejected. An OpenSSL context is created per handshake, with its own store
of approved client leaf certificates; system trust is not modified or used.

The `trusted_live::Host` binds Registry peer IDs to verified certificates and
issues private handles. Each connection stages registration, sends the
`axiom-live-trusted/1` confirmation and then activates after another policy
check; an unsuccessful confirmation never publishes a target. Each policy
change fences matching connections before synchronously disconnecting them.
Pending handshakes crossing a policy change are rejected; reconnect requires a
new TLS handshake and fresh Registry target. A revoked board does not disconnect
other registered boards on the same device. An interrupted dispatched write has
unknown outcome and is not replayed. The remote Agent can have already applied
that write, so its own local authorization must also be revoked.

`serve_websocket` adapts the accepted TLS connection to 80's `FrameIO`, upgrade,
and bounded WebSocket parser. It enforces one write lock per connection, limits
the handshake and frame read durations, rejects duplicate JSON keys and excessive
nesting, and closes on invalid frames. A caller must separately bound concurrent
TLS handshakes and configure accepted-socket timeouts before invoking it. It
owns the receive loop and explicitly disconnects from the Registry on exit;
the host and Registry must outlive it, and the caller closes the fd only after
it returns. Repeated identical grant calls also fence the matching connection.

Standalone verification on macOS with an existing OpenSSL 3 installation:

```sh
clang++ -std=c++20 -Wall -Wextra -Werror -pedantic \
  -I/opt/homebrew/opt/openssl@3/include \
  tools/axiom-cli/mcp/trust.cpp tools/axiom-cli/mcp/test_trust.cpp \
  -L/opt/homebrew/opt/openssl@3/lib -Wl,-rpath,/opt/homebrew/opt/openssl@3/lib \
  -lssl -lcrypto -pthread -o /tmp/axiom-c2-trust-test
python3 tools/axiom-cli/mcp/test_trust.py /tmp/axiom-c2-trust-test /opt/homebrew/opt/openssl@3/bin/openssl
```

The test creates disposable keys and certificates in a temporary directory and
uses IPv4 loopback. Python and the OpenSSL CLI are test-only; the native module
uses libssl and libcrypto. The TLS WebSocket integration test requires the 80
Registry, frame and upgrade commits `59b68ca8647bdb87a77dfc4db587e9ddd323e22c`,
`59fabaf394b6a6a8fdc5a1abbfe9e70e8e5da232`,
`251c18a111ae637ac9d16c8a51cc8aa6284184df` and
`88f3dabd88f5266d57b5cca6685ccad76f9f24ca`, plus locked nlohmann-json 3.12.0.
It exercises real loopback mTLS and WebSocket registration with simulated board
replies; it does not establish a real Web/WASM board or real-device result.
In an isolated checkout containing those commits and this module, compile and
run it with `JSON_INCLUDE` pointing to the locked `single_include` directory:

```sh
clang++ -std=c++20 -Wall -Wextra -Werror -pedantic \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  -I"$JSON_INCLUDE" -I/opt/homebrew/opt/openssl@3/include \
  tools/axiom-cli/mcp/{trust,trusted_live,trusted_websocket,test_trusted_websocket}.cpp \
  tools/axiom-cli/live/{registry,ws_frames,ws_handshake}.cpp \
  -L/opt/homebrew/opt/openssl@3/lib -Wl,-rpath,/opt/homebrew/opt/openssl@3/lib \
  -lssl -lcrypto -pthread -o /tmp/axiom-trusted-websocket-test
python3 tools/axiom-cli/mcp/test_trust.py /tmp/axiom-trusted-websocket-test /opt/homebrew/opt/openssl@3/bin/openssl
```

The receive loop currently closes an idle connection after 30 seconds without a
complete frame; reconnect requires fresh authentication and a new read. This
candidate has not established a production heartbeat or reconnection policy.

The local test dependency is OpenSSL **3.6.4**, macOS arm64, with SHA-256
`7c68067f18e0c029eff061b338fa90633b8b34216687d37c622b5bc1eca9c309` for
`libssl.3.dylib` and
`989b3d55e47b79f434ec9204abf03fd18bb70045d2d8e4fc33ac777d30c128b7` for
`libcrypto.3.dylib`. These hashes identify this test machine's existing binaries,
not an accepted or reproducible release lock. OpenSSL 3.6.4 is Apache-2.0;
distribution requires its license and applicable notices. This local `libssl`
depends on `libcrypto` and both depend on macOS `libSystem`; the local dylib
install names point into Homebrew and are unsuitable for a portable package.
Before any release, the owner must choose and lock verified per-platform
published artifacts and hashes, package both libraries and applicable provider
modules/licenses with correct loader paths, and verify signatures and clean-host
loading. The C1 offline package has no OpenSSL dependency and remains unchanged.
No production OpenSSL lock or package has been approved by this candidate.
