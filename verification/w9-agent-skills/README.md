# W9 independent evidence and integration gate

This is an interim W9 result, not final acceptance. The starting tree was clean
at `a2404742aac8c41001c6814a820cdb3196340298`. The examples call the existing
W6 Native SDK-backed `axiom scene new`, `patch`, `query`, and `render`; they do
not call a W7 layout interface or a W8 executor. The parameter generator emits
only a patch for an empty Scene JSON interchange board. It does not implement a
Runtime, layout engine, project owner or sandbox.

## Local evidence, 2026-12-24

On macOS arm64, Node 22.14.0, a local copy of the W6 acceptance CLI and Native
framework was used. Its Native manifest states SDK `2.9.0.0`, source revision
`a2404742aac8c41001c6814a820cdb3196340298`, dirty `false`, and
`NOT_QUALIFIED`; framework SHA-256 is
`b91f62bda30d28ea77f5cbd2475809b8c60c3825a6d687c74b119959660e5bb0`.
The CLI SHA-256 is
`3b098d9921c57b827674e467fa00d215909fd7893e39a3419f2e25f12208cfaa`.
The Semantic Web SDK also resolved offline from the locked store. No SDK was
installed or changed in another workspace. The locked dependencies were not
rebuilt from source.

`calm Discover Deliver` and `warm Sketch Review` were applied and rendered in
the actual Native Runtime. Both PNGs were visually inspected: two equal boxes,
separate legible labels and a straight bound arrow without visible overlap or
clipping; colors matched their respective palettes. The generated previews in
the local `out/w9-cases` directory have SHA-256
`8677dce95460987b7b21f16fc3c10c2511ad8aac9e4e4311b25a1baa6b82c2e0`
and `4df73e97bec9bdd9e063d6e37d37a2634696e13ed4e511c3bcd165528b5dba1f`.
These hashes identify the initial manual examples, not cross-platform pixel
goldens. Each generated file has five editable Scene JSON objects. Preview alone
does not establish presentation receipts, project durability or general text fit.

The real W6 managed CLI test imported the retained synthetic AXMB fixture with
its explicitly authorized CJK font, added a shape to a W5 managed copy, saved,
reopened, and read back three objects and three resources; stale version refusal
and unchanged external source were checked. The external-file test separately
edits the fixture, saves a new AXMB file, reopens it and checks shape and
resource readback. These project tests do not save the two style examples as
AXMB and do not prove the W7/W8 workflow.

## Reproduce

Use a W6 SDK and CLI built from the same exact revision and an isolated SDK
copy. Build and dependency instructions are in `tools/axiom-cli/README.md` and
`packages/axiom-mcp/headless/README.md`. The executable must be installed beside
its matching framework. Paths below point to that copy, not a shared install.

```sh
export AXIOM_W9_NATIVE_SDK="$PWD/out/w9-tools"
export AXIOM_W9_CLI="$AXIOM_W9_NATIVE_SDK/bin/axiom"
AXIOM_W6_NATIVE_SDK="$AXIOM_W9_NATIVE_SDK" AXIOM_W6_CLI="$AXIOM_W9_CLI" \
  AXIOM_W6_PROJECT_SAMPLE="$PWD/verification/w6-project/fixtures/axis-web.axiom" \
  node --test verification/w6-project/managed-cli.test.mjs
node --test verification/w9-agent-skills/*.test.mjs
```

For persistent previews and actual invocation, follow the template README with
fresh filenames; automated tests clean up their temporary files. Tests assert
parameter substitution, shape colors, endpoints, PNG format and no-replace
behavior. Inspect the previews as well: tests do not measure text bounds.

## Required follow-up before W9 acceptance

After both W7 and W8 are independently accepted, the coordinator must supply
their exact accepted SHAs and redispatch W9. In an isolated verification
environment, bind those actual interfaces and use representative styles with
changed parameters, exercise their layout and execution, inspect actual PNGs,
save and reopen the resulting editable project with resources, and document
exact calls, commits, visual findings and repeatable steps. Do not merge W7 or
W8 implementation into W9's independent delivery or substitute mocks. Preserve
external save-as and W5 managed ownership rules; `visibleIndex` is only visible
objects, not a full hierarchy. Until that work is done, W9 remains pending.
