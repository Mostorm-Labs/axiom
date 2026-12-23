# Private trust building block

This code is an isolated candidate, not an enabled remote service or SDK API.
It opens no listening socket, performs no discovery, stores no user settings and
does not implement WebSocket framing or `axiom-live-trusted/1` registration.
The existing CLI does not link it. A host must supply both those pieces before
any remote service can be enabled, and must keep the feature disabled until
actual device authorization has been implemented and verified.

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

The returned connection's identity is immutable and comes from the verified
certificate. `allowed` checks device identity, certificate validity, and the
current board grant. It does not check whether the socket is still live, close
connections on revocation, or cancel already dispatched work. An embedding
transport must maintain an unforgeable unique handle and live state, check both
live state and `allowed` for registration, before each dispatch, and before
returning each response. It must fence connections and in-flight requests on
revocation, rotation or disconnect; an interrupted write has unknown outcome.
Revocation and a later re-grant must not resurrect old in-flight requests.
TLS and frame I/O need transport-owned synchronization; SSL calls on one
connection must not run concurrently. TLS registration must stage the target,
send the confirmation, then activate it after rechecking trust, as required by
the Live Registry contract. None of this integration is implemented here.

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
uses libssl and libcrypto. The test sends bytes over two authenticated TLS
connections and checks policy; it is not an end-to-end board or Registry test.
OpenSSL 3.6.4 on macOS arm64 was used for development; the library is not yet a
repository-locked or packaged CLI dependency and this candidate is not a
release qualification. Other platforms and real devices remain unverified.
