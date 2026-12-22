# @mostorm/axiom-protocol

Independent generated Protobuf wire package for Node and Web; no canvas, Session or WASM. The authoritative schema is `schema/axiom/v1/proto` in Axiom; the bundled `proto/`, `descriptor.pb`, protobuf.js reflection schema and TypeScript types are generated copies. Package version and build identity track `sdk/version.json` and the release build number.

```ts
import { Operation } from '@mostorm/axiom-protocol';
const op = Operation.decode(bytes); // single raw Operation Uint8Array
const item = op.payload?.setObjectSize?.items?.[0];
if (item) item.width = 120;
const newBytes = Operation.encode(op); // Uint8Array
```

`decode` copies input and configures a new protobuf.js Reader with `discardUnknown=false`, never changing the global Reader default. It keeps unknown fields at each message level, including repeats, bytes and 64-bit wire values. Edit the decoded message in place: unknowns are non-enumerable `$unknowns`. Encoding requires the same root object returned by this module’s `decode`, and rejects removal, alteration or replacement of nested objects that carried unknowns. Spread, JSON conversion or structured cloning of the root produces a new object and is rejected because unknown-field provenance cannot be verified; arbitrary unrecognized JS properties also reject. Preserve the original bytes for forwarding and recovery. Old clients cannot infer the meaning of unknown fields, so application policy must decide whether editing known fields is compatible with future semantics. If a message with a oneof has unknown fields, `encode` refuses the entire operation because the field could be a newer oneof branch; forward the original bytes unchanged or upgrade. Multiple known arms also reject. This conservative rule can reject harmless future additions. Do not delete or mutate `$unknowns` unless intentional.

Bytes and IDs are `Uint8Array` (IDs are 16 bytes in Axiom), uint64 and int64 decode to `long` objects, not JS numbers. Encoding rejects unsafe JS integers, out-of-range 32-bit integers, string-form binary fields and string-form 64-bit values; use `Long` for full-width values. The package requires protobuf.js to have Long support and fails initialization rather than silently losing 64-bit precision. Node with the declared `long` dependency supports this; browser bundlers must include `long` and configure protobuf.js so `protobuf.util.Long` is present before importing the package. The module does not alter protobuf.js globals. Schemas and types cover all current proto fields; oneof properties are represented as optional fields. Encoding does not provide Axiom canonicalization, envelope/structural or document-state validation, deduplication, replay, resource or durability guarantees; the existing SemanticCodec is stricter and rejects unknown fields. A valid protobuf message is not proof of an applicable Operation. Both directions enforce a 32 MiB Operation limit, with encode checking output after allocation; set tighter upstream memory/concurrency limits for untrusted data. This package does not validate nested Axiom limits and protobuf semantics may differ from Axiom edition/validation rules.

Plain protobuf.js requires loading the full matching schema or descriptor yourself, selecting `auditoryworks.axiom.v1.Operation`, and setting `reader.discardUnknown=false` on each Reader before decoding. `Operation` above packages that schema and policy. See the repository `verification/benchmarks/operation_codec/protobufjs/UNKNOWN.md` for the preservation benchmark and simulated future-schema cases. Retention is not byte-for-byte canonical preservation: protobuf.js can reorder wire fields, and repeated appearances of a known singular field follow protobuf last-value semantics, so do not use re-encoded bytes as a signed or canonical identity without explicit rules.

## Local generation and release rehearsal

From the Axiom root, with Node 22 and the locked Semantic SDK Store available:

```sh
npm ci --prefix sdk/protocol --ignore-scripts
python3 tools/release/protocol_package.py generate
python3 tools/release/protocol_package.py check
python3 tools/release/protocol_package.py dry-run --output out/protocol-candidate
```

`check` regenerates from the authoritative proto and compares descriptor, JS schema, TypeScript and copied protos. The dry run creates a tarball and invokes `npm publish --dry-run --ignore-scripts`; it does not publish. The separate `publish` action requires an exact verified tarball, source run and build number, `--confirm-package @mostorm/axiom-protocol`, `AXIOM_PROTOCOL_PUBLISH=1`, and registry credentials; it checks revision, clean build identity, schema, package bytes and existing registry integrity before publication. Never publish a local build 0 as a qualified release; release builds use the shared positive workflow build number and immutable npm version policy in `sdk/VERSIONING.md`.

With the native fixture target built using the command below, the package tests can be rerun with:

```sh
python3 tools/setup_build_environment.py --semantic --facts-output /tmp/axiom-operation-bench-facts.json --status
python3 - <<'PYCODE'
import json, pathlib, subprocess
from tools.semantic.cmake_consumer import consumer_cmake_arguments
f=json.load(open('/tmp/axiom-operation-bench-facts.json'))['environment']
subprocess.run(['cmake','-S','.','-B','/tmp/axiom-operation-bench-build','-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DBUILD_TESTING=OFF','-DCANVAS_BUILD_SEMANTIC=ON','-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON','-DAXIOM_BUILD_PROTOCOL_FIXTURES=ON',*consumer_cmake_arguments(pathlib.Path(f['AXIOM_SEMANTIC_RUNTIME_ROOT']),pathlib.Path(f['AXIOM_PROTOC']))],check=True)
PYCODE
cmake --build /tmp/axiom-operation-bench-build --target axiom_parser_kinds_fixture --parallel 4
/tmp/axiom-operation-bench-build/runtime/semantic/axiom_parser_kinds_fixture /tmp/axiom-parser-fixtures
node sdk/protocol/test.mjs /tmp/axiom-parser-fixtures sdk/protocol/descriptor.pb
/tmp/axiom-operation-bench-build/runtime/semantic/axiom_parser_kinds_fixture verify_protocol /tmp/axiom-parser-fixtures
/tmp/axiom-operation-bench-build/runtime/semantic/axiom_parser_kinds_fixture reject_unknown /tmp/axiom-parser-fixtures/simulated-future.bin
/tmp/axiom-operation-bench-build/runtime/semantic/axiom_parser_kinds_fixture reject_unknown /tmp/axiom-parser-fixtures/simulated-future-oneof.bin
```

The test future schema is synthetic, not a claim that such a production version exists. The SDK release workflow builds and tests a protocol candidate first. An actual Web preview publication also publishes the same-version protocol preview to the existing private registry with the `web-preview` tag; an actual tagged SDK release publishes the protocol package under the stable version with the `latest` tag. PRs and validation-only runs never publish.

For an independent validation run, dispatch the SDK workflow on main with `protocol_validate=true` and all other modes off. For protocol-only publication or recovery after a partial failure, dispatch on main with `protocol_publish=true`, the original completed SDK workflow `protocol_source_run` and its exact `protocol_source_revision`, and all other modes off. The original run must have a successful candidate job, use attempt 1, and identify a commit on main. The job downloads the original candidate artifact, checks its source and shared build number, and does not recompile it. Registry credentials use the same restricted `@mostorm` npm configuration and `AXIOM_NPM_TOKEN` as the other SDKs. An existing identical version is accepted only if its tarball integrity and tag match; a differing tarball, tag, authentication error or inconclusive registry query fails without overwrite. If a previous publication succeeded but verification was interrupted, retrying the exact artifact is safe; a changed tag needs explicit operator investigation rather than automatic rollback. Artifacts expire according to Actions retention, so retain verified artifacts for any later publication retry.

Validation-only candidates expire after one day; tagged release and actual publication candidates keep the existing 90-day retention. Retry a validation-only candidate within that window or preserve its verified artifact separately.

The packed candidate has been exercised in Chrome both as an explicit import-map setup and through an esbuild browser bundle with a bare package import; the latter included protobuf.js and `long` without application globals. Browser compatibility beyond those configurations requires consumer testing.
