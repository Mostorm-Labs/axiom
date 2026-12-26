# Opt-in local headless owner (source candidate)

This source-profile integration combines the Native C SDK, the existing SDK
Controller adapter, `@mostorm/axiom-live`, and the W4 Gateway. It is not yet an
npm export or a production deployment. The default MCP and Gateway entry points
do not start it. It requires Python 3, Node 22.14+, the matching 2.11.0.0
Native development SDK and a host-owned private directory. Use mode 0700 on
macOS. Windows x64 requires trusted CPython 3.12.10+, a private NTFS store
and private project directory created with `os.mkdir(path, 0o700)`, and the
matching ICU data beside the private Python host as described in the local
package README. A non-shared handle pins the lock until the worker exits.
The directory is an explicitly authorized
single-document store. Other operating systems and hostile processes with the
same OS account are not qualified.

One native owner process holds the directory's kernel lock, performs the
filesystem writes, and owns the native Session on its single thread. Losing
that process releases the lock only when its Runtime has stopped. Checkpoints
are staged, file-synced, atomically renamed, and directory-synced. They contain
the full SDK Snapshot and every manifest resource byte, with content hashes;
the bounded total is 32 MiB. Missing, stale, oversized, or mismatched resources
reject the checkpoint. No encryption, remote storage, cloud acknowledgement,
multi-host coordination, or arbitrary external writers are provided.

The host must use `beginBrowser` before enabling a browser writer. The trusted
browser participant must fence input and all command routes, drain admitted
calls, capture `captureCheckpoint` using the supplied revision, stop its live
Agent, and successfully close its SDK Controller before returning the checkpoint
to `takeFromBrowser`. The host verifies and restores it before granting the
Headless Agent. This is a cooperative host protocol: a disconnected socket or a
browser crash alone is not a close receipt. A browser that can bypass the host
and write its own independent document is outside this lock's authority.

`authorize` explicitly enables the Headless facade; the W4 Gateway still checks
its browser and per-MCP-session grants independently. `revoke` fences new
dispatch but cannot undo an admitted operation. A durable revocation waits for
admitted work, persists the withdrawal, and requires an explicit later grant.
Each queued facade call, project export and managed import remains bound to
the grant under which it was submitted; a later grant cannot revive it. A
write revoked before Runtime dispatch is rejected after restoring the clean
marker. If revocation occurs after dispatch, the owner checkpoints any
completed result, reports `WRITE_OUTCOME_UNKNOWN`, and fences itself. The host
must establish that the previous writer has stopped and inspect the checkpoint
before deciding on a new write; it must not replay the original request.
For the reverse handoff, stop
the Headless Agent through `giveToBrowser`; it drains admitted calls, records
browser ownership, closes the native Runtime, and returns a checkpoint for the
new browser. Old Controller instances and their basis values are invalid after
close. Successful edits are snapshotted and resources saved before their
response is returned. Local durability is distinct from cloud acknowledgement.

The store records a `pending` marker before each admitted Headless write. On an
interruption or an unknown result, the host stops accepting work and a restart
refuses to resume or replay that write. A crash while the browser owns the
document likewise leaves a browser marker and requires host reconciliation;
it cannot infer that the old writer stopped or that RAM was saved. A clean
checkpoint may be explicitly resumed with a fresh Session and fresh target.
The host allocates a monotonically increasing checkpoint revision and encodes a
single-writer recovery frontier; it does not store an Operation journal or
restore History. The SDK's Scene JSON tools retain their documented limited
object subset; unsupported document content rejects the Scene read rather
than being silently omitted. PNG export and Snapshot/resource custody remain
separate capabilities.

`service.mjs` is a runnable source example using newline-delimited trusted
administrative messages on stdin. Send `start` with a config containing
`library`, `directory`, `documentId`, exact `origin`, `board`, `peerId`,
`browserToken`, `clients`, and optional `autoAuthorize`. The response contains
only its loopback port and state. The host sends `beginBrowser`, then after a
confirmed close `takeFromBrowser` with the checkpoint and optional `authorize`;
`status`, `giveToBrowser`, `authorize`, `revoke`, and `stop` complete the
example lifecycle. `revoke` persists the withdrawn grant, so `autoAuthorize`
cannot silently re-enable it on restart; a later trusted `authorize` explicitly
grants it again. Keep the stdin channel private and supply secrets there, not
in arguments, URLs, logs, or files served to the browser.

For a new document in an empty store, the trusted operator can send
`{"id":2,"action":"createProject","authorize":true}` after `start`.
The W5 owner opens an empty Runtime and checkpoints it before granting the
Agent. This does not create a `.axiom` file: use `importManaged` for managed
identity and `saveProjectAs` to publish a separately authorized, non-overwriting
file. If creation or checkpointing has an unknown result, stop the owner and
inspect the store before deciding what to do; do not replay the request.

## Reproduce the isolated tests

Use a clean checkout, the locked Emscripten 6.0.6 compiler, Chrome, the locked
Semantic Store and prebuilt Skia packages. `npm ci` in `packages/axiom-mcp`
requires access to the private SDK registry. For local verification an isolated
dependency prefix containing the locked public packages and a matching local
SDK may be used instead. No registry or release publication is required.

```sh
python3 tools/setup_build_environment.py --core --semantic --target web-wasm32 --facts-output out/w5-web-facts.json --status
python3 tools/setup_build_environment.py --semantic --target web-wasm32 --offline --status
python3 tools/bootstrap_deps.py --web
python3 tools/skia/fetch.py --profile tools/skia/profiles/r1-full-v1.json --lock r1-full-skia-sdk.lock.json --target web-wasm-webgl2 --variant release
python3 verification/w5-headless/build_web.py --facts out/w5-web-facts.json --emsdk .deps/emsdk --skia .deps/skia-sdk/web-wasm-webgl2/release --build out/w5-web-build
python3 tools/release/build_native_sdk.py --target macos-arm64 --build out/w5-native-build --output out/w5-native-sdk --offline --macos-adhoc-sign
cd packages/axiom-mcp && npm test && cd ../..
AXIOM_W5_NATIVE_SDK="$PWD/out/w5-native-sdk" node --test verification/w5-headless/controller.test.mjs verification/w5-headless/owner.test.mjs packages/axiom-mcp/test/headless-gateway.test.mjs packages/axiom-mcp/test/headless-multiboard.test.mjs packages/axiom-mcp/test/headless-service.test.mjs
AXIOM_W5_WEB_SDK="$PWD/out/w5-web-build/sdk/web" AXIOM_W5_NATIVE_SDK="$PWD/out/w5-native-sdk" node --test packages/axiom-mcp/test/headless-browser.test.mjs
```

Set `AXIOM_W5_CHROME` when Chrome is not at the macOS default. The tests use
synthetic data, temporary private directories, short-lived Chrome profiles and
loopback listeners. The service and storage tests run actual Runtime and MCP
calls; explicitly noted response-loss windows are test-injected. Browser input
is synthetic. Cross-machine transport, other browsers, physical input, and
power-loss durability have not been qualified.

## Opt-in managed Web page

The trusted stdin operator may enable an additional **loopback-only** managed
Web adapter after explicitly importing a project into the W5 private store.
It is disabled by default and does not grant the general W4 Agent any W5
administrative capability. It serves its own page and a matching local Web SDK
on `127.0.0.1`; this is a separate, same-machine source example, not the LAN
Demo or a production service. The existing standalone Web Demo remains usable
offline and continues to save external files as copies.

Start the normal service and use `openProjectFile` (with authorized resource
bytes and `authorize:true`) followed by `importManaged`. Keep the private
stdin/stdout channel and the returned lease secret. The following administrative
messages illustrate the remaining steps; substitute the actual values returned
by the earlier calls and use an absolute, physical matching Web SDK directory.
For this page alone, trusted `start` can instead set `webOnly:true` alongside
`library`, `directory`, `documentId` and an optional `projectDirectory`; this
starts no W4 listener or Agent and requires no external credentials. It returns
`port:null`. A stored project may use explicit `autoAuthorize:true` unless the
host starts in `recoveryReadOnly` mode.

```json
{"id":1,"action":"start","config":{"webOnly":true,"library":"/absolute/native-sdk/lib/axiom.framework/axiom","directory":"/absolute/private-w5-store","documentId":"the-document-id","projectDirectory":"/absolute/authorized-projects"}}
{"id":2,"action":"openProjectFile","name":"source.axiom","resources":[],"authorize":true}
{"id":3,"action":"importManaged"}
{"id":10,"action":"startManagedWeb","sdkDirectory":"/absolute/matching-web-sdk"}
{"id":11,"action":"webPairs"}
{"id":12,"action":"webApprove","code":"the-page-pairing-id","managedId":"the-existing-managed-id","documentId":"the-existing-document-id","permissions":["read","write"],"ttlSeconds":300}
{"id":13,"action":"webRevoke","code":"the-page-pairing-id"}
```

The empty resource array is valid only when the source and installed Runtime
already supply every referenced resource. Otherwise the trusted operator must
provide each explicitly authorized resource as `{sha256,bytes}` with canonical
base64; missing or mismatched bytes reject the import.

`startManagedWeb` returns a loopback URL without credentials. Open it locally;
compare the short-lived pairing ID on the page with the one printed on trusted
stderr or returned by `webPairs`. Only the stdin operator can approve that
exact pending connection, select the existing managed/document IDs, select
`["read"]` or `["read","write"]`, and set a 1–3600 second grant. The ID is
not an authorization token. A grant is kept in host memory and is bound to one
connection, generation and project. Refresh, disconnect, expiry, revocation,
host failure, or a second page requires a new pairing and approval. The page
never receives the W5 lease, management credentials, or filesystem paths.
Host and nonempty WebSocket Origin must exactly match the numeric loopback
listener; cross-site requests and non-loopback peers reject. Initial static
navigation can omit Origin, as browsers do, but grants nothing. CSP blocks
external script and framing. Static font routes serve only the repository's
licensed SDK faces; document and user resource bytes travel only after approval.

On write-authorized open, W5 stops its Agent, drains admitted work and hands
the full checkpoint to the page. The dedicated page offers bounded editing
controls for a rectangle, image transform and sticky text; it does not expose
general host administration or the complete Demo toolbar, and pointer/IME
input on its canvas is disabled. Before save or return it fences input, checks
for pending edits, verifies a complete SDK render, captures every resource and
closes the browser Runtime. W5 validates the document, checkpoint, resources,
current owner, lease and expected file version. `saved` is sent only after the
managed file and checkpoint are durable. A plain return transfers the checkpoint
without replacing the file. Reopen requires an explicit page action. If a font,
image or rendering resource is unavailable, the operation fails and the source
file remains unchanged. The retained sample's ASCII and CJK sticky edits are
tested with its explicitly supplied font on Web and Native; this does not
qualify arbitrary fonts or glyphs. Arbitrary external writers remain outside
the managed-owner guarantee.

Disconnect during browser ownership or an admitted save is an unknown outcome:
the page does not reconnect or replay, and W5 retains its recovery marker.
A fresh pairing can be approved **read-only** to inspect the current managed
file, without granting a writer or clearing the marker. A default service
restart refuses the marker. For deliberate inspection after restart, a trusted
operator can set `recoveryReadOnly:true` on `start`, call `startManagedWeb` with
`recoveryOnly:true`, then approve a fresh read-only pairing. This never resumes
or replays the lost write; reconciliation and eventual removal of the blocked
marker remain explicit host responsibilities. A dispatched save may finish
before withdrawal takes effect, so inspect the file before deciding what to do.
Recovery mode also suppresses `autoAuthorize` and all write actions when the
last checkpoint happens to be clean, so an unanswered save is still inspected
before any writer is deliberately granted again.

Run the real browser/service acceptance and the in-flight disconnect test after
building matching SDKs and installing the local MCP test dependencies:

```sh
export AXIOM_W6_NATIVE_SDK="$PWD/out/w6-native-sdk"
export AXIOM_W6_WEB_SDK="$PWD/out/w6-web-build/sdk/web"
export AXIOM_W6_PROJECT_SAMPLE="$PWD/verification/w6-project/fixtures/axis-web.axiom"
node --test packages/axiom-mcp/test/managed-web.test.mjs packages/axiom-mcp/test/managed-web-races.test.mjs
```
