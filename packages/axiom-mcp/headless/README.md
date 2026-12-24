# Opt-in local headless owner (source candidate)

This source-profile integration combines the Native C SDK, the existing SDK
Controller adapter, `@mostorm/axiom-live`, and the W4 Gateway. It is not yet an
npm export or a production deployment. The default MCP and Gateway entry points
do not start it. It currently requires macOS, Python 3, Node 22.14+, the
matching 2.9.0.0 Native development framework and a mode-0700 private POSIX
directory owned by the host user. The directory is an explicitly authorized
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
