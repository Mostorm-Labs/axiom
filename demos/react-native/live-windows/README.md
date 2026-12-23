# RN Windows Live host lifecycle candidate

The RN integration seam is off by default and accepts only a P0 loopback `ws:`
URL. The Windows Demo board menu has a device connection panel, but it supplies
no native adapter and explicitly reports that secure pairing is unavailable;
it cannot enable a connection. The panel's pairing, per-board grant, revocation
and stop state machine is tested with a simulated adapter. Windows TLS transport,
non-exportable or protected TLS keys, and platform verification remain required
before connecting a real adapter or enabling the controls.

The Windows Demo can explicitly inspect an already provisioned current-user
client certificate by its SHA-256 fingerprint. The native preflight requires a
valid client-auth certificate and a matching CNG key with no export permissions;
it neither creates credentials nor exposes the private key. A separate optional
probe uses WinHTTP to open and close a TLS WebSocket on loopback after Windows
certificate/name verification and an exact server certificate fingerprint check.
Both native paths are uncompiled and untested on Windows in this workspace; they
are not the persistent message transport, pairing implementation, or SDK bridge.
The Demo remains unavailable for connection regardless of preflight results.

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
registration confirmation. It has no native socket factory in the Demo yet.
With the committed 49 `live-rpc.ts` and `ws` placed in an isolated directory,
run the wire test with:

```sh
AXIOM_P1_WIRE49_DIR=<directory> node --experimental-transform-types --test demos/react-native/live-windows/test/demo-live-wire49.test.mjs
```

The native preflight's standalone Windows build entry is
`test/build-native-identity.ps1` from an x64 Visual Studio developer environment;
it does not provision or install certificates.
The Demo's Windows Credential Manager module stores only a bounded grant
snapshot; it has not been compiled or tested on Windows, does not hold TLS
private keys, and is not wired into the Node host or Demo UI. Multiple processes
using the same credential target are not coordinated. The caller must provide
system-protected TLS credentials and a trustworthy storage implementation.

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
