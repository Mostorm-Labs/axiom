# Axiom repository instructions for AI agents

These instructions apply to the entire repository. Read them before planning or
changing implementation, public APIs, builds, dependencies, CI, or workflows.

## Architecture and public API boundaries

### Understand ownership before coding

Before implementation, inspect the affected modules and identify the existing state
owner, command/commit path, dependency direction, and public entry point. State the
intended scope and API impact in the implementation plan or progress update. Extend
the existing owner instead of adding a shortcut around it.

Use `docs/notion/manifest.yaml` to locate current authority. For SDK work, also read
the relevant contracts in `docs/planning/sdk/js-v1-contract.md`,
`docs/planning/sdk/windows-consumer-v1.md`, and
`docs/planning/sdk/shell-axis-preview-contract.md`. Distinguish current authority,
draft/proposed documents, historical designs, implementation reality, and evidence.
An old diagram or an existing internal method does not by itself authorize a new
public API. This file guides implementation; it does not redefine semantic schemas
or freeze a new ABI.

### Module responsibilities

| Area | Responsibility and boundary |
| --- | --- |
| `sdk/web`, `sdk/windows` | Consumer entry points, transport types, validation, and platform integration. Delegate editing behavior to shared Runtime owners. |
| `sdk/common` | Private Session decoding and adaptation. Do not create another document, selection, or history owner here. |
| `runtime/composition`, `runtime/control` | Runtime assembly, ownership, command admission, execution coordination, and receipts. Keep concrete composition internals private. |
| `runtime/input`, `runtime/interaction`, `runtime/ink`, `runtime/text` | Shared input, editing sessions, tool behavior, and text behavior. Platform adapters feed these existing paths. |
| `runtime/semantic` | Canonical document state, Operations, validation, atomic apply, and codecs. Canonical mutations follow the existing OperationEngine path. |
| `runtime/scene`, `runtime/render` | Derived scene, spatial data, rendering, and presentation. These are not alternate canonical document owners. |
| `runtime/foundation`, `schema` | Shared contracts/value types and versioned formats. A header being under `include/` does not make it a consumer SDK contract. |
| `demos` | Standalone SDK consumers, shared UI, host samples and Demo assets. Preserve the existing React Native package exports during staging. |
| `runtime/platform` | Private platform adapters and host font integration shared by SDK targets and verification consumers. Keep application UI out of these targets. |
| `apps` | WPF screen annotation for debugging the Windows SDK and the brush qualification lab. Keep the WPF consumer independent of product repositories. |
| `verification` | Verification hosts, retained fixtures, and opt-in `pocs`. Production SDK builds must not depend on these hosts. Keep the historical build profiles separate from the Demo UI. |

The usual consumer path is Shell -> SDK facade/transport -> private Session/adapters
-> shared Runtime owners -> OperationEngine -> canonical document, with derived
scene/render state for presentation. High-frequency input and IME use their existing
adapter paths; do not force them through a new parallel command implementation.
Keep product navigation/account/UI in the Shell and storage/network/synchronization
in the external Data/Axis owner. Runtime commit, local durability, presentation, and
cloud acknowledgement are distinct states.

### Keep consumer contracts separate from implementation

- Web consumers use the root exports in `sdk/web/axiom.mjs` and the types in
  `sdk/web/axiom.d.mts`. Keep the WASM module, HEAP access, bridge exports, and native
  wrappers behind the facade; do not return them as public business APIs or require
  private deep imports.
- Windows consumers use `sdk/windows/include/axiom/api.h`: a C/POD ABI with opaque
  handles and explicit buffer ownership. Do not pass internal C++ classes, STL
  objects, exceptions, or cross-CRT allocation ownership across the DLL boundary.
  `axiom.hpp` is a caller-side wrapper; its application-owned C++ values do not make
  internal C++ Runtime interfaces part of the DLL ABI.
- The source developer profile, including `RuntimeComposition` and its abstract
  facade, is separate from the ordinary JS/DLL consumer contract. Keep its Pimpl
  boundary and keep `AXIOM_INSTALL_DEVELOPER_COMPONENTS` opt-in. Do not copy its
  broader semantic C++ types into the consumer SDK or enable qualification seams
  for normal consumers.
- Public value DTOs, ObjectId/DocumentId, opaque tokens, read-only state snapshots,
  serialized Operation/Snapshot/resource bytes, and documented host surface handles
  are valid contracts. Specify ownership and lifetime for every buffer or handle.
- Do not expose `RuntimeCompositionCore`, `CanvasEditingRuntime`, mutable object
  stores, selection/history owners, scene/compiler internals, or Skia/GPU/tile
  objects through public fields, pointers, references, accessors, or debug commands.
  Do not duplicate canonical state, editing rules, history, or identity allocation
  in an SDK, demo, UI, or platform wrapper.

### Implement and verify the actual boundary

For each new or changed public capability:

1. Reuse the owning Runtime path and expose the smallest capability needed by the
   consumer. If the public contract has a gap, describe and address it explicitly;
   do not reach into private state to work around it.
2. Define request/result DTOs, validation, ID/token widths, version compatibility,
   buffer copy/borrow/release rules, lifetime, thread/reentrancy behavior, and
   error/receipt semantics. Preserve full identity/generation stamps and lossless
   integer transport. Do not equate admission with commit or persistence.
3. Update the matching public declarations, bindings, contract documentation, and
   relevant external-consumer verification. Cover invalid, stale, or foreign
   handles/tokens when the changed capability uses them.
4. Inspect JS package exports, DLL export symbols, CMake install rules, and release
   packaging as well as source headers. Normal consumer packages must not install
   private Runtime headers or standalone internal/dependency archives, or expose
   test/qualification interfaces.
5. Run checks appropriate to the affected path. The runtime boundary checker is
   useful but does not cover every current SDK entry point; use real exported SDK
   calls and package/consumer checks when those boundaries change. Web verification
   must use matching JS declarations/wrapper, WASM, and resources from the build.

For the current local development workflow, use the Web/WASM SDK demo as the primary
interactive verification path. Shared Runtime behavior belongs in the shared owner;
a Web pass alone does not establish another platform's ABI or packaging correctness.

### NearHub Canvas native consumers

When a NearHub Canvas product checkout is available in the same workspace, use
its `apps/native/README.md`, `.pm/03-information-architecture.md`, and existing
Product Shell as the consumer scenario and acceptance reference. Reproduce SDK
gaps through the public boundary. When a requested scenario needs an engine or
platform adapter change, update the owning path, the public contract as needed,
and the relevant external consumer verification. Keep navigation, authentication,
design, and local persistence in the product Shell and Axis.

Develop integration changes in a dedicated Axiom worktree. For a Native SDK
candidate, run `tools/release/build_native_sdk.py` for the affected target using
the locked SDK dependencies. The NearHub product targets are iPadOS/iOS,
Android and Windows x64. Hand off the full install
directory with its manifest, SDK version, revision, target, dirty state, and
verification evidence. In the NearHub checkout, use `scripts/native-sdk.py smoke`
with that directory and rerun the product scenario on the target platform. The
Apple probe uses the native header and Metal in the iPhone or iPad Simulator.
The Android NDK probe loads the installed SO. The WPF probe uses the Windows C
ABI and an HWND on the Dispatcher thread.

### Share interactive Web demos on the LAN

Whenever you start an interactive Web/WASM SDK demo, bind the server to `0.0.0.0`
or the selected LAN interface so other computers can use it. Serve the built SDK
directory with its matching JS, WASM, and resources. Use HTTPS for the LAN URL
because the demo needs a browser secure context to create a document.

```bash
python3 tools/release/demo_package.py --web-sdk "$AXIOM_WEB_SDK_DIR" --output "$AXIOM_WEB_DEMO_DIR"
python3 demos/web/serve.py \
  --directory "$AXIOM_WEB_DEMO_DIR" --host 0.0.0.0 --port 4186 \
  --tls-cert "$AXIOM_DEMO_TLS_CERT" --tls-key "$AXIOM_DEMO_TLS_KEY"
```

Use a test certificate that covers the advertised LAN address or hostname and
keep its private key outside the served directory. Skip staging when using an
already assembled Demo. Open the LAN URL and verify that the demo initializes before sharing `https://<LAN-address>:<port>/example.html`
with the user. Tell the user if the development certificate needs site-specific
browser approval.

## Windows RNW remote development and verification

For SSH, SCP and SFTP tasks from another device, including “用 Windows 远程验证”,
start with the [Windows RNW remote development runbook](docs/planning/sdk/react-native/windows-remote-debug.md).
It uses Axiom's [pinned axfoundation bundle](tools/windows-remote/axfoundation.lock.json)
for first-time setup, device checks, worktree reuse, locks and deployment. Read
the registered device rules and check the account, free space, active tasks and
running version before changing the device. Resolve requests for installation,
elevation, migration or a version conflict with the device operator.

Reuse a requested commit already on `origin`. Push a feature branch first when
local changes need verification. Build the RNW Demo in the registered task
worktree at the full requested SHA. Stage the complete package before seeking
authorization for a foreground switch. Report the actual SHA, Demo readiness,
verified interactions and log location. Merge and release only when separately
requested.

## Dependency policy: consume published SDKs first

Axiom has accepted, locked prebuilt dependencies. Ordinary development and CI must
consume those published packages instead of rebuilding equivalent dependencies from
source.

### Semantic SDK v2

`semantic-sdk.lock.json` on `main` is the accepted Semantic SDK v2 consumer authority.
For normal development, tests, and new workflows, resolve it through the repository
entry point:

```bash
python tools/setup_build_environment.py --semantic --status
```

When the lightweight core dependencies are also needed, use:

```bash
python tools/setup_build_environment.py \
  --core \
  --semantic \
  --facts-output out/build-environment.json \
  --status
```

For cross builds, select the final runtime ABI explicitly, for example:

```bash
python tools/setup_build_environment.py \
  --semantic \
  --target android-arm64-v8a \
  --facts-output out/build-environment.json \
  --status
```

The resolver selects a native host `protoc` plus the locked target runtime and
materializes them in the persistent SDK Store. Reuse the emitted environment facts,
especially `AXIOM_PROTOC`, `AXIOM_SEMANTIC_RUNTIME_ROOT`, and `CMAKE_PREFIX_PATH`.
For CMake consumers, prefer `tools.semantic.cmake_consumer.consumer_cmake_arguments`
instead of inventing package-search logic.

Authoritative usage details are in `docs/semantic-sdk-store.md`.

### Forbidden by default

Unless the task explicitly owns Semantic SDK production/release or historical
reproduction, do **not**:

- run `tools/bootstrap_deps.py --semantic-codec`;
- create or populate `.deps/protobuf`;
- rebuild Protobuf, Abseil, utf8_range, or `protoc` just to satisfy a consumer build;
- install Homebrew/Chocolatey/system Protobuf as an ad-hoc replacement for the locked
  SDK;
- vendor another copy of those packages into a workflow or feature branch;
- change `semantic-sdk.lock.json` as part of unrelated feature work.

If the locked SDK cannot be resolved, treat that as a resolver/Store/authority problem
and investigate it. Do not silently fall back to a source rebuild.

### CI and new workflow rule

New workflows that need Semantic must use the same locked consumer path as local
development. The normal pattern is:

1. check out the repository;
2. install the platform toolchain required by the target (for example NDK or
   Emscripten when cross-compiling);
3. run `tools/setup_build_environment.py --core --semantic --target <target>` and
   capture its facts or GitHub environment output;
4. configure CMake with the emitted target runtime and host `protoc`;
5. build/test the project without rebuilding the Semantic dependency stack.

SDK resolution does not replace the OS/compiler toolchain. Installing a target
compiler is allowed; rebuilding the already-published Semantic SDK is not.

When validating cache/Store behavior, use a second `--offline` resolution to prove the
locked materialized packages are sufficient.

### Skia

Ordinary development and CI must use the accepted prebuilt Skia SDK supply chain and
`r1-full-skia-sdk.lock.json`. Do not run a fresh Skia GN/Ninja build unless the task
explicitly owns Skia SDK production/release. See
`docs/architecture/SKIA_SDK_SUPPLY_CHAIN.md`.

## Local caches

`<worktree>/.deps` remains the interface for lightweight/core source dependencies and
may be shared across worktrees with `tools/link_shared_deps.py`. Semantic SDK v2 uses
its separate persistent SDK Store; `.deps/protobuf` is a legacy path and must not be
reintroduced.

Before adding any dependency-install step, first check the repository lock files,
`docs/semantic-sdk-store.md`, and the existing setup scripts. Prefer reuse of accepted
artifacts over downloading or compiling a new copy.

## SDK versioning and publication

When preparing an SDK version PR, follow [the Chinese changelist procedure](docs/sdk-version-pr.md).
Run `python3 -m tools.release.changelist prepare X.Y.Z --scope full` (or `--scope web`)
against the selected main source. Read the actual diff, contracts and tests, write and
review the Chinese product changes, then use the printed pinned command with your draft.
Include only the resulting `docs/release-notes/X.Y.Z.md` and exact version sync.
Keep the existing note on a retry and review subsequent product changes. Do not
publish, send messages, or edit a released version as part of preparation.

Follow `sdk/VERSIONING.md`. Product/SDK/API display `X.Y.Z.Build`; `X.Y.Z` follows
SemVer compatibility: X for breaking public API changes, Y for backward-compatible
features/deprecations, Z for backward-compatible fixes/performance/security work.
Build is the shared positive main release-workflow run number, allocated once and
passed to all platforms. Local unqualified builds use 0. A new compilation run
gets a new Build; a publication-only retry reuses the exact verified artifacts.
Do not rebuild jobs in an old run or change published packages/tags/assets.

`sdk/version.json` owns logical `version` and local `buildNumber`. Generated SDKs,
Demo manifests and readBuildInfo must agree on the full build identity. npm
package.json uses three-part `version` plus numeric `buildNumber`; never put four
parts in npm version. npm identity remains name@X.Y.Z, so changing only Build cannot
republish an existing npm version. GitHub tags remain immutable `vX.Y.Z`, Release
titles show `Axiom SDK X.Y.Z.Build`, and npm uses `latest`. API/ABI/data version
contracts remain separate. Historical frozen authority/evidence stays unchanged.

A tag becomes immutable once its SDK is published as a GitHub Release or npm
version. To repair an unpublished candidate created by the current release task,
first cancel its run, preserve its exact revision/evidence, and confirm neither
publication exists. Updating that owned candidate requires an exact old-ref lease
and a complete new release verification run. Never rewrite published tags/assets.
