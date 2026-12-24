# W6 project adapter: local source-profile work in progress

This directory exercises the AXMB v1 adapter and the existing exclusive
Headless owner. It does not yet establish W6 acceptance or a public SDK API.
Axis remains the owner of the file format; the Runtime remains the owner of
the document. Scene JSON is a separate, limited interchange format.

`fixtures/axis-web.axiom` is an actual export made by the NearHub Canvas Web
Axis in its December 2026 compatibility probe using Axiom 0.5.0. Its content
is synthetic: a sticky and a 16-by-16 magenta image. `axis-native.axiom` is the
corresponding native re-export. They are retained copies, not user documents.
Both contain the same 747-byte Snapshot and 121-byte image blob; their manifests
differ. SHA-256 values are:

```
axis-web.axiom     65e2261dd6565641eaca58964f98724641e6dc97697469e5e1b93ef9fab44a6b
axis-native.axiom  464fcbe3fe9720ce86460a34997a85e36785bddfbaff0eb5119e1b0252d8c829
```

The original Web export does not include the referenced CJK and Excalifont
bytes. Tests supply the exact checked-in application font as an explicitly
authorized resource and the Runtime supplies the embedded face; the exported
candidate contains all three resource blobs. A missing or mismatched resource
rejects instead of publishing an incomplete candidate. Callers must obtain
permission to use any external resource they supply.

On Native restore, the private host rebinds known managed fonts from the
document's already-authorized resource bytes by exact content hash; it does not
fetch fonts or read ambient filesystem paths. Unknown faces remain in the
document, and an unavailable render is reported rather than substituted.

For a trusted source-profile host the internal functions are:

```js
import {openProjectBundle, captureProjectBundle} from './sdk/native/node/project-bundle.mjs';
const {controller, project} = await openProjectBundle(host, inputBytes, {
  resolveResource: entry => authorizedResources.get(entry.sha256),
});
// Fence all other writers while capturing. Revision and file publication are
// the host's responsibility; this function returns bytes only.
const outputBytes = await captureProjectBundle(controller, project.manifest.documentId, '4', project);
```

The opt-in Headless owner also has `openProject(bytes, resolveResource)` when
its store is empty and `exportProject()` after authorization. It retains the
original bundle and its unreferenced blobs in its private W5 store, refuses
concurrent open, and fences on a failed persistence operation. The private
`service.mjs` stdin protocol accepts `openProject` with canonical base64
`project`, an array of `{sha256, bytes}` resources, and an optional trusted
`authorize: true`; `exportProject` returns base64 bytes. Those administrative
messages are not MCP tools. As with W5, checkpoint resources have a 32 MiB
combined limit and its private store has a 64 MiB serialized limit.

An authorized Live MCP client can call `live_project_basis` to read the
generation-fenced object index and resource metadata, including image and font
hashes. `live_project_create_shape` and `live_project_transform` require that
client's fresh complete project basis. If the SDK cannot enumerate a hierarchy,
the index is explicitly null/unsupported and `visibleIndex`, when available,
separately identifies visible objects without claiming a complete index. A visible
or independently known ID can still be used with the basis. For example:

```json
{"name":"live_project_basis","arguments":{"target":{"sessionId":"s","canvasId":"c","connectionId":"current"}}}
{"name":"live_project_create_shape","arguments":{"target":{"sessionId":"s","canvasId":"c","connectionId":"current"},"basis":"use the complete returned basis object","shape":{"objectId":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab","kind":"rectangle","bounds":{"x":40,"y":40,"width":30,"height":20}}}}
```

The string in the example is a placeholder: pass the full returned basis as
an object. Read again before each write; after an uncertain outcome reconcile
instead of replaying. These two operations are a bounded subset of document
editing, not a general command executor. The C++ CLI supports them through its
existing Live MCP route. Its opt-in `project` source helper can also inspect,
add a shape or transform an AXMB file and publish a non-overwriting copy; see
`tools/axiom-cli/README.md` for the explicit helper and resource authorization.
The Web Demo opens an AXMB as a separate board and downloads an AXMB copy; it
does not modify the selected source file. A separate opt-in W5 managed page provides paired managed editing and save; see `packages/axiom-mcp/headless/README.md`.

For an explicitly imported W5 managed project, `live_managed_info` returns the
managed ID, document ID, saved revision and hash, without exposing the lease.
Call `live_project_basis`, then `live_managed_save` with that basis and the
complete returned managed stamp. A stale stamp returns `status: conflict`; an
external source returns `status: saveAsRequired`. Only the current authorized
owner can publish. The trusted stdin service also provides `importManaged`,
`managedLease`, `readManaged` and `saveManaged`; these are administrative
actions and the returned lease is a secret. See `in-place-design.md` for the
cooperating-writer boundary and recovery requirements.

For explicit POSIX file access, the trusted service config can supply an
absolute, physical `projectDirectory`. `openProjectFile` takes a basename
`name`, the same `resources` array and optional `authorize`; `saveProjectAs`
takes a different basename and never replaces an existing name. Example:

```json
{"id":2,"action":"openProjectFile","name":"source.axiom","resources":[],"authorize":true}
{"id":3,"action":"saveProjectAs","name":"copy.axiom"}
```

Empty resources work only when the bundle and installed Runtime already supply
all referenced bytes. The helper rechecks the authorized directory identity,
opens input without following a final symlink, checks for changes during the
read, stages and fsyncs the candidate, and publishes via a no-replace link.
`PROJECT_FILE_EXISTS` means the destination was not replaced;
`PROJECT_PUBLISH_OUTCOME_UNKNOWN` requires inspecting the destination before
any retry. A read-time fingerprint is not a lock against later external edits.
Directory security and hostile processes under the same user account are not
qualified. The original file is never replaced by these operations.

For the retained fixture, after building the matching SDKs using the W5 build
instructions, run in an isolated checkout:

```sh
export AXIOM_W6_NATIVE_SDK="$PWD/out/w6-native-sdk"
export AXIOM_W6_WEB_SDK="$PWD/out/w6-web-build/sdk/web"
export AXIOM_W6_PROJECT_SAMPLE="$PWD/verification/w6-project/fixtures/axis-web.axiom"
node --test verification/w6-project/*.test.mjs packages/axiom-mcp/test/headless-project.test.mjs
AXIOM_W5_NATIVE_SDK="$AXIOM_W6_NATIVE_SDK" node --test verification/w5-headless/controller.test.mjs verification/w5-headless/owner.test.mjs
```

The browser test uses headless Chrome, loopback HTTP and an isolated temporary
profile. It compares object identity, image and font resource hashes, and PNG
pixels with a one-level and 0.1% changed-channel tolerance for this fixture.
Set `AXIOM_W6_CHROME` if Chrome is not in the standard macOS location. Missing
SDK or sample environment variables cause the corresponding tests to skip.

**Remaining work:** the native CLI project host remains a source-profile opt-in,
and MCP project editing is limited to shape creation and transforms; Scene
methods still reject objects outside their documented subset. The service is an
administrative source example. Managed in-place save is limited to the W5
exclusive store. The independent Demo remains save-as only; a separate paired W5 page supports managed save with bounded editing controls. Uncooperative external writers, actual
power-loss testing, cross-version product readback, and a wider resource/font
corpus remain unqualified. No hard guarantee is
made about noncooperating file writers or a crash after publication. Do not use
this work as evidence that item 93 is complete.
