# RN Windows Live host lifecycle candidate

The Windows Demo has a candidate native transport, Controller adapter and
device connection panel. It stays disabled because the native module reports
`loopbackOnly:false` until Windows compilation and isolated transport
qualification succeed; do not change that flag merely to bypass the gate. The
pairing, per-board grant, revocation and stop state machine has been tested with
a simulated native adapter and store.

The Windows Demo can explicitly inspect an already provisioned current-user
client certificate by its SHA-256 fingerprint. The native preflight requires a
valid client-auth certificate and a matching CNG key with no export permissions;
it neither creates credentials nor exposes the private key. A separate optional
probe uses WinHTTP to open and close a TLS WebSocket on loopback after Windows
certificate/name verification and an exact server certificate fingerprint check.
The persistent candidate uses asynchronous WinHTTP with no proxy, redirects
disabled, system TLS validation and exact server certificate pinning. Native
paths are uncompiled and untested on Windows in this workspace. The Demo remains
unavailable for connection regardless of preflight results.

The host supplies `createLiveAgent` from the matching P0 Agent, the attached
public RN Controller, the RN WebSocket implementation and a platform CSPRNG
`newId()` returning a fresh opaque string on every call. No controller internals
or native Session token cross this seam. Configure the local P0 server's exact
Origin and authentication separately; the host must ensure the RN socket sends
that Origin. Do not put the token in a URL, log, test fixture, or persistent
settings. Call `grantLoopback` only after the user explicitly authorizes this
particular board; it grants the Agent read and write access. Call `boardChanged`
before switching or replacing that board, and `revoke` or `close` on consent
withdrawal or teardown. The next grant requires new IDs and consent.

P0 Agent still owns registration, target checks, SDK calls, re-read before
each write, disconnect recovery and no replay of unknown writes. Revocation
closes its connection and fences queued calls, but an already admitted SDK call
can complete. Runtime commit does not mean presentation or durable storage.
File mode is independent and unchanged.

The independent in-memory pairing policy and its limitations are described in
[PAIRING-CONTRACT.md](PAIRING-CONTRACT.md). It is not installed as a security
gate on the P0 server. `tls-host.mjs` separately provides an opt-in Node mTLS
listener bound only to `127.0.0.1` and calls the 49 trusted adapter interface.
An isolated test uses 49 commit `eba5c706fbf581e5f8393e9c0650c60415bf83cd`
with its registration wire handler, real mTLS and a simulated Controller and
store. The test-only store persists across host recreation in memory.
The standalone `demo-live-trusted.mjs` Agent forwards requests to its supplied
public Controller only after the current socket receives the matching trusted
registration confirmation. Its native socket factory is behind the disabled
Windows qualification gate described above.
With the committed 49 `live-rpc.ts` and `ws` placed in an isolated directory,
run the wire test with:

```sh
AXIOM_P1_WIRE49_DIR=<directory> node --experimental-transform-types --test demos/react-native/live-windows/test/demo-live-wire49.test.mjs
```

The native preflight's standalone Windows build entry is
`test/build-native-identity.ps1` from an x64 Visual Studio developer environment;
it does not provision or install certificates.

For isolated Windows qualification, use the same Visual Studio toolset and
Windows SDK as the Demo, a matching SDK install and RNW dependencies. Run
`test/build-channel-state.ps1` and `test/build-native-winhttp.ps1` from that
developer environment. The latter runs a no-network fail-closed test by default.
For its optional loopback cases, start `test/winhttp-fixtures.mjs` with
`AXIOM_TEST_CERT`, `AXIOM_TEST_KEY`, `AXIOM_TEST_CA` and `AXIOM_TEST_MODULES`
pointing to test-only fixture material and the locked `ws` package. Supply its
ports and pre-provisioned client/server fingerprints to:

```powershell
test/build-native-winhttp.ps1 -ClientFingerprint <sha256> -ServerFingerprint <sha256> -EchoPort <port> -RejectPorts @{Redirect=<port>;Handshake=<port>} -DisconnectPort <port> -CancelPort <port>
```

An optional alternate server certificate provides a wrong-peer fixture. The
fixture binds only `127.0.0.1`; neither script installs certificates or changes
system trust. A separately qualified Windows test environment must already trust
the test server chain and contain the selected client certificate/key. Running
these scripts does not build or launch the RNW Demo; use its existing `build.ps1`
after staging matching SDK packages for that separate build check.

The Demo's Windows Credential Manager module stores only a bounded grant
snapshot and uses an exclusive named lease. It has not been compiled or tested
on Windows and does not hold TLS private keys. The caller must provide
pre-provisioned certificates with an accessible non-exportable CNG key.

The mock tests run with `node --test demos/react-native/live-windows/test/*.test.mjs`.
They exercise the actual P0 Agent and a simulated socket and controller. An
optional test uses 49's committed local route with real loopback WebSockets and
simulated device authentication and Controller. It needs a separate directory
containing 49's committed `live-rpc.ts` and its `ws` dependency, then runs with
`AXIOM_P1_49_DIR=<directory> node --experimental-transform-types --test demos/react-native/live-windows/test/route49.test.mjs`.
The TLS test uses temporary test certificates, verified on both endpoints, and
does not modify system trust. These tests do not verify RN's WebSocket, random
ID provider, native Controller, Windows credential APIs, a physical device, or
a screen. The RN bundle must
also be staged with the matching Agent and required globals before this seam
can be used by the Demo; no new public SDK API or package export is implied.

Pending authorized physical verification: build a matching Windows RN SDK and
Demo, obtain device and board consent, then test wrong device, revocation,
disconnect during a write, reselect/read, edits/readback and PNG screenshot on
the approved device. Do not run those tests against a real large screen without
separate authorization.

To exercise the 49 wire handshake and this host against **real Web SDK/WASM
Controllers** on one Mac, use a separately built matching Web SDK, the 49
`eba5c706fbf581e5f8393e9c0650c60415bf83cd` `live-rpc.ts` and its `ws` package,
plus an existing `playwright-core` installation and Chrome executable:

```sh
AXIOM_P1_WEB_SDK=<absolute-web-sdk-js-dir> \
AXIOM_P1_WIRE49_DIR=<absolute-isolated-49-dir> \
AXIOM_P1_BROWSER_MODULES=<absolute-node-modules-dir> \
AXIOM_P1_CHROME=<absolute-chrome-executable> \
node --experimental-transform-types --test demos/react-native/live-windows/test/real-web-mtls49.test.mjs
```

The test listens only on loopback and creates temporary mTLS certificates. It
uses a Node replacement for the Windows transport, certificate inspection and
both authorization stores; the Controller calls execute in isolated Chrome
against the supplied Web SDK. A write response is intentionally held after the
real Controller commits so revocation can test the unknown-result/no-replay
case. This does not qualify WinHTTP, CNG, Windows Credential Manager, the RNW
native Controller or physical devices. The Demo qualification gate remains off.
