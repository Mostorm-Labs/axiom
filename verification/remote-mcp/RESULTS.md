# W4 Remote MCP gateway verification

Baseline: PR 219 merge `157bf40f954d5c4728ccc7f1a63bd66111fbc720`.
The first read-only vertical increment is `e058547dea821f40e26de4eb2742a5447aca3159`;
the complete candidate is the commit containing this report. Tests below were
run against the complete candidate's source. No public listener, deployment,
user browser profile, global certificates, or user configuration was changed.

## Actual local results

macOS arm64, Node 22.14.0/npm 10.9.2, Chrome 159.0.8154.113, MCP TypeScript
SDK 1.32.3, protocol negotiation using its latest 2025-11-25 revision. The Web
SDK is the existing complete 2.8.0.0 Build 0 artifact from clean revision
`e177b58213f4a13fd523e1527ef10d97a5f80f1c`. Compared with the W4 baseline,
the affected SDK/Runtime differences are SDK README and Runtime tests only;
no SDK/Runtime implementation was changed. Root JS SHA-256 is
`277bc719e1685cf0263d6b9ce103e731b195e9aea889b8d99f84619a50625648`;
WASM SHA-256 is
`a70c905d90009e646c1ed1cc2718aae1ada90e6196172edc7b01e4758ee723f3`.
The shared build was read, not modified.

- Real MCP SDK Streamable HTTP clients and two real Chrome WebSocket Agents
  used the real matching SDK and Runtime. Both cleartext **loopback only** and
  TLS on **loopback only** exercised discovery, explicit selection, empty read,
  import, atomic no-change, incremental patch, reread, PNG export and browser
  decoding. TLS used a temporary
  self-signed IP certificate: the Node child trusted only that CA and Chrome's
  fresh profile used a temporary SPKI-scoped exception for that test key.
- Two distinct users had boards with identical display names and separate
  identities. Client A could not read B; B's browser read-only grant denied a
  write despite its client's write grant; another client with a read-only
  server grant was denied; an A basis borrowed by another MCP session was
  rejected before dispatch. A live W2 CLI edit invalidated the remote basis,
  and a real W3 WebMCP read observed the edit through its independent route.
- A real SDK incremental batch committed its first item, rejected the next,
  and returned the partial result and `remainingFrom`; reuse of the old read
  was denied. After a real SDK commit, a **test-injected response delay** held
  the browser result while the gateway actually terminated the WebSocket.
  The client observed `LIVE_WRITE_OUTCOME_UNKNOWN`, the Agent reconnected with
  a new connection ID, the old ID failed, reread found the committed change,
  and its write count stayed at one. The same held-response procedure tested
  browser-grant revocation during a committed write; the socket really closed
  and no other user's target was affected. This is real connection loss with a
  deliberately injected timing window, not an uncontrolled network outage.
- `npm test`: 29 package tests including real MCP clients and simulated
  Controllers. Negative tests cover HTTP Origin on GET/POST/DELETE, forged Host,
  missing/wrong credentials, unsupported MCP protocol version, using another credential's MCP session ID, wrong
  WebSocket Origin, invalid browser credential and authenticated registration
  for an ungranted board. A held simulated write showed client-grant revocation
  actively closes its HTTP stream and does not replay the write. A missing
  browser authorization callback fails closed; withdrawing that callback's
  grant during a held simulated write cannot return a successful receipt. The packaged
  example host and example MCP read client were also run together with a
  simulated Agent and did not print their credentials.
- Agent's existing 17 tests, Live RPC/Agent contract's 6 tests, the existing
  shared-owner route's 4 tests, W0/W2/W3
  contract and adapter's 8 tests, generator consistency, and four MCP release
  package verifier tests passed. A temporary MCP tarball passed the repository
  package verifier and was installed with the matching Web SDK in an isolated
  outside-checkout npm consumer; its root gateway exports and TypeScript
  declarations resolved. A separately
  packed Agent 0.2.0 was also installed in a temporary outside-checkout consumer
  and its root export resolved. The MCP package version is 0.4.0; neither was published.

`npm ci` against the public registry cannot resolve the private
`@mostorm/axiom@2.8.0` package. For this local run, public dependencies were
installed into a temporary prefix and the already verified matching SDK build
was installed there; no lock, registry, system, or user configuration was
changed. Normal release validation must use the actual private SDK candidate.

## Reproduce

Install the package's locked dependencies with access to its private SDK, or
provide an equivalent isolated test environment containing the complete matching
SDK. Use Node 22.14+, openssl, and Chrome; the tests create temporary files and
profiles and bind only `127.0.0.1`.

```sh
cd packages/axiom-mcp
npm test
npm run test:contract
AXIOM_W4_WEB_SDK=/absolute/path/to/sdk/web node --test test/gateway-browser.test.mjs
AXIOM_W4_WEB_SDK=/absolute/path/to/sdk/web node --test test/gateway-tls.test.mjs
cd ../axiom-live
npm test
cd ../..
node --test verification/web-cli/cli.test.mjs verification/webmcp/adapter.test.mjs verification/web-commands/contract.test.mjs
python3 tools/command-contract/generate.py --check
python3 -m unittest tools.release.tests.test_mcp_package
```

Set `AXIOM_W4_CHROME` to Chrome's executable when it is not at the macOS default.
The browser test deliberately enables the experimental `WebMCP` feature to
exercise W3; it fails rather than substituting a mock if unavailable. The TLS
wrapper creates a one-day test certificate and an SPKI-scoped browser exception
for only that test, and cleans both up. The reference host, browser setup and
real MCP read client are documented in the packaged MCP README.

## Boundaries and remaining work

TLS was exercised only on loopback with an isolated test certificate, not across
machines or through a proxy; no production CA, DNS deployment, OAuth provider,
identity provisioning, credential expiry/rotation, or external authorization
service was tested. Static scoped secrets are not MCP OAuth authorization;
their owners must provision, protect and revoke them. The gateway is a candidate
integration boundary, not a production security or availability certification.
No persistence, cloud acknowledgement, physical input, Windows or other browser
is claimed. A client-facing HTTP disconnect on client revocation can convey
only an unknown outcome, and a browser may finish a previously admitted write
after revocation. Session IDs and same-name labels are not identity credentials.
