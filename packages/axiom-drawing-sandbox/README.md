# Bounded drawing scripts

This host-side interpreter consumes JSON data and uses the existing W1
`createWebCommandClient` commands. It owns no canvas, resource, history,
permission, identity allocation, persistence or layout state. The host chooses
and registers the exact target and checks its own grants on each command. The
script cannot choose a target, invoke JavaScript, a shell, a file or a network
API. This is an instruction boundary, not a JavaScript process isolation
mechanism: the caller, command client and optional layout adapter are trusted.
Never pass an untrusted function as the adapter.

```js
import {runDrawingScript} from './index.mjs';
import {exampleScript, exampleParams} from './example.mjs';
// `client` is the host's registered createWebCommandClient(), `target` is its
// explicit route. Both are supplied by the host, never by the script.
const result = await runDrawingScript({client, target,
  script: exampleScript, params: exampleParams});
```

For a later batch edit, `translationExample(objects, dx, dy)` in the same
example module accepts explicit Scene objects obtained from an authorized read
and returns `{script, params}` for `runDrawingScript`. It supplies both the
captured before values and desired transforms; stale values conflict rather
than overwrite another edit. IDs in the example are fixed demonstration IDs;
the integrating host must choose unique IDs appropriate to its target.

`script` and `params` are JSON strings. The script is exactly
`{"version":1,"steps":[...]}`; parameters are a JSON object. A sole
`{"$param":"name"}` at any value position is replaced with that named JSON
value; a parameter's contents are literal and not recursively interpreted.
Unknown or malformed parameters and unknown fields/instructions reject before
any dispatch. The closed instructions are:

* `{"op":"read"}`: obtain the full Scene JSON and opaque basis from the
  target. The Scene view supports only the SDK's documented subset.
* `{"op":"patch","changes":[...],"atomic":false}`: issue the existing
  `live_patch`, or `live_patch_atomic` when atomic is true. The optional atomic
  field defaults to false. Changes are ordinary SDK ScenePatch DTOs; the SDK
  validates their semantics and resources. Atomic support and its subset are
  established by the command client; there is no fallback.
* `{"op":"preview"}`: issue `live_screenshot` and return its PNG result.
* `{"op":"layout","request":...}`: hand JSON text for the resolved request
  to a *trusted host-supplied* `layoutAdapter`, which returns JSON text
  containing an array of ScenePatch update DTOs. Each ID must be unique, and
  each before/after pair must be identical except for finite `transform` tx and
  ty; the interpreter checks this before an incremental patch. This is a reserved bridge, not a W7 implementation or a
  claim of compatibility with any proposed W7 API. The integrating host must
  explicitly adapt the actual verified W7 interface and ensure the result is
  compatible with ScenePatch and its resource constraints.

An example layout call is `runDrawingScript({client, target, script,
layoutAdapter: async requestJson => JSON.stringify(hostLayout(JSON.parse(requestJson)))})`;
`hostLayout` stands for a trusted integration adapter, not a supplied API.
The adapter receives no client, basis or target from the interpreter. It must
not itself write the canvas. The host must acquire Frame bounds, direct child
IDs and rectangles from a trustworthy source in the same coordinate system,
map W7's per-ID translation plan onto matching authorized Scene before values,
and enforce its intended object scope. The command grant is target-wide, not
per-object. W7 and W9 integration remains to be verified.

`createFlowAdapter(planFlow, objects)` in `example.mjs` demonstrates adapting
W7's reported `planFlow({frame,children,direction,padding,gap,align,distribution})`
signature. It checks that the returned world-space translation matrices cover
exactly the supplied child IDs and converts them to ScenePatch updates using the
host's authorized Scene before values. Pass the actual W7 function and a
`layout` request matching its verified contract. The host is responsible for
confirming direct child membership and coordinate spaces. The example only
works for Scene-supported objects; it has not verified nested Frame editing.

Each write requires a preceding `read` within the same run and consumes its
complete basis; subsequent writes need another read. The full program is
structurally validated before dispatch, but runtime permission, conflicts,
resources and SDK semantic validation remain authoritative. `status:complete`
means instructions returned, not that the canvas was saved or presented.
`status:stopped` includes the zero-based failing `step`, prior `results`, and
an `error` if the call threw. A `status:failed` SDK result is retained in
`results`, including any committed prefix and `remainingFrom`; no later
instruction runs. The interpreter never retries a write. A thrown dispatched
write can have an unknown outcome; stop, wait for any in-flight operation to
settle, explicitly read and reconcile before deciding whether a new write is
appropriate. A read alone does not fence an in-flight write. Reinvoking the
interpreter is an explicit host decision, not automatic reconciliation.

Each JSON input is limited to 256 KiB, 20,000 value nodes and depth 24. The
expanded program is subject to the same node, depth and approximate byte bound;
at most 64 steps and 512 total patch changes including adapter output are
allowed. Adapter output is parsed with the same limits. The SDK independently
limits screenshot bytes, scene and resources. No deadline can cancel an SDK
operation or trusted adapter already in flight; a hung call blocks its run.
These bounds do not establish an OS-level CPU, heap or wall-clock sandbox.

The interpreter exposes no save operation. Host-managed save is limited to the
existing W5 exclusive owner; external projects require a non-overwriting copy.
It does not change W6 resource authorization, or use `visibleIndex` as a full
hierarchy. See `sdk/api/scene-json.md` and `verification/w6-project/README.md`
for constraints and durability semantics.
