# W10B non-publishing candidate validation

This is a record of a local rehearsal, not a release qualification. The source
used for every candidate and test below was clean commit
`d37e788b5e295dbdcee4c014678eef58569a2b7c` (main and the integration branch at
the start of this work). SDK identity is `2.10.0.0`, with local Build 0.
The evidence-only commit containing this file is later than the source commit;
it does not claim the packages were rebuilt from that evidence commit.

## Baseline and limits

The latest main runs for that source revision were
[Main regression](https://github.com/Mostorm-Labs/axiom/actions/runs/51714379252),
[Main local mac](https://github.com/Mostorm-Labs/axiom/actions/runs/51714379147),
and [Main local win](https://github.com/Mostorm-Labs/axiom/actions/runs/51714379158),
all successful. Their job-level skips remain skips; these runs are evidence of
their actual workflows, not of additional candidate packages. PR 230 remained
open and was not modified: its `macos / required` and `pr-gate` checks failed
after the hosted macOS native job was abandoned. No code regression was
established from that failure or the current main runs.

Local execution was on macOS arm64, Xcode 27.0, Apple clang 21.0.0,
Python 3.12.14, CMake 4.0.1, Ninja 1.11.1, Node 22.14.0 and Emscripten
6.0.6 with its Node 24.19.0; browser checks used Chrome 159.0.8154.113.
Semantic SDK v2 release set `14e3d492c9b7f9705dcb89df8dd3f8abbddb7d1bc026bf3084de45bdc317d5ea`
resolved offline for the targets used. Its Protobuf version is 36.0 and
Abseil version is 20250512.1. The locked prebuilt Skia SDK was used; no
dependency source rebuild or publication was performed. Android used NDK
27.2.12479018 and an isolated Android 34 arm64 emulator. The Apple probe used
an isolated iPhone 17 Pro simulator on iOS 26.2 and the installed SDK's public
header and Metal framework. Both temporary simulators were stopped after use.

Windows candidate packaging and actual Windows DLL/RNW consumer execution,
iOS device packaging and execution, Android physical-device execution, and
other CPU/OS combinations were not performed here. Existing main CI results
do not fill those candidate-package gaps. No NearHub product checkout was
changed or run as part of this rehearsal.

## Retained candidates

The independent directory on this machine is
`/Users/qing/orca/artifacts/axiom-w10b-d37e788b`. It contains full install
directories, manifests, extracted consumers, build and test logs, and these
archives (SHA-256 shown):

| File relative to that directory | SHA-256 |
| --- | --- |
| `axiom-cli-macos-arm64.zip` | `7ca29ce22d34a1238c302f1501d90b763b1dc047333a4d4bcd47a40a99d7c6f8` |
| `mostorm-axiom-react-native-macos-2.10.0.tgz` | `38b84888bdac74438bc6c34541764533cbee8766b5cf942861dd17ba8c7a2af5` |
| `axiom-ios-simulator-arm64-sdk.tar.gz` | `90d95757f9c3acd966d377de803dfcffe7c69df3de35fe2af19262a4ad7f9d2b` |
| `axiom-android-arm64-sdk.tar.gz` | `fd35f4bae29ed666aa18fd026ab72a9d7c0b2c052208aa4dde14f73fe443d610` |
| `web-assets-rerun/axiom-sdk-js.zip` | `5d5ad4c1e9e5b019809117e7e0aff21cd4870599f2754625c5978ce27996f5df` |
| `web-assets-rerun/axiom-demo-web.zip` | `a394f9e06e686f3c58cebc8658370875142928688969a3ecfec2597b2b9b5e43` |
| `mcp-candidate/axiom-mcp.tgz` | `750429434d2a4b9940bee014d9d0932eae5e1d1ddfad25209126498847b31040` |
| `mostorm-axiom-live-0.2.0.tgz` | `b9e0d14bfc98e4a5d0fe57ca78d8f8b71adba77915dc9cca07f75ef77620e9e5` |
| `protocol/mostorm-axiom-protocol-2.10.0.tgz` | `002a1ed72a8ac68ee72131b41fd4fa46adc538749a946c35e84815446aaac6bd` |

The first Web SDK ZIP used for MCP has SHA-256
`fff4bee4542f5e1cf56f98cae18f4655b5e1dcaa26f0bdb75a2ba9571426f87b`.
The corresponding first Demo ZIP has SHA-256
`3af3bb29c4da8926d513d729814b093eeb73cf2c2072572af3069c8b41b66fcd`.
Each first and rerun ZIP has the same entry names and identical SHA-256 for
every uncompressed entry, despite differing ZIP bytes. The separately packed
Web npm tarball used by the installed MCP consumer has SHA-256
`ebc3b59a779346dd00fd8ebc009f68913a9edcc8dfc741c2e1128e64b0798582`.
Native install manifests identify the source, dirty state, target, version,
and individual file hashes. The CLI and macOS framework use local ad hoc
signatures; this does not establish notarization or release qualification.

## Results

- The macOS SDK headless C consumer created a session, wrote and queried a
  shape, exported PNG, exercised resources, buffer ownership and invalid
  handles. The extracted macOS RN tarball passed the same native test.
- The CLI build passed 23 CTests including Native MCP stdio, file connection,
  Live loopback, command contracts and CLI. The extracted CLI ZIP passed
  signature checks and `verify_macos_package.py`, plus the MCP clients and
  file connection tests using the packaged binary.
- Android arm64's installed shared library was loaded on the isolated Android
  34 emulator. The headless C consumer wrote, queried and exported a PNG;
  `android-headless-test.log` and `android-headless.png` are retained. The
  iOS simulator SDK passed the public-header Metal synthetic import/reload
  qualification: four objects, ten frames and snapshot reload, including the
  larger 1000-object reload (`ios-metal-test.log`).
- The complete Web candidate command succeeded on its second invocation,
  including the matching WASM, JS, resources, ZIP/npm consumers, browser and
  Demo checks. The first invocation failed after a CPU worker result reported
  PASS because Chrome exited 2 during shutdown. A targeted CPU worker rerun
  passed with exit 0. A separate initial Demo retry then timed out waiting for
  canonical input under a held frame; its next run passed, as did the complete
  Web rerun. See `web-build.log`, `web-remaining.log`, `demo-browser.json`,
  `demo-browser-retry.json`, and `web-build-rerun.log`. These observed flakes
  remain unexplained; Chrome's log contained display-link errors and GPU
  stalls, which do not by themselves establish a root cause.
- TS MCP built against the first same-source SDK ZIP: 29 tests and six
  contract tests passed. The resulting MCP tarball and matching Web npm
  tarball were installed in an independent consumer; stdio creation, patch,
  save, reopen and rejection checks passed (`mcp-installed-test.log`).
- Live's 20 source tests passed; 19 installed-package agent tests passed with
  mocked controller and transport, not a real SDK/host integration. Protocol
  package generation matched the locked schema; an installed consumer tested
  20 operations, native SemanticCodec readback, unknown-field rejection and
  TypeScript declarations. Protocol packaging contracts passed 20 tests.
  Release packaging contracts passed 56 tests and MCP contracts seven.

## Reproduction entry points

Use a clean checkout at the source revision above. Resolve dependencies with
`python3 tools/setup_build_environment.py --core --semantic --status` and
repeat Semantic resolution with `--offline` for each target. Use the locked
Skia fetcher and `python3 tools/bootstrap_deps.py --web` for the locked
Emscripten toolchain. Do not use a locally rebuilt Semantic or Skia stack.

- Run `python3 tools/release/build_native_sdk.py --target <target> --offline
  --build <fresh-build-dir> --output <fresh-install-dir>` for `macos-arm64`,
  `ios-simulator-arm64` or `android-arm64-v8a`; Android additionally needs
  `--ndk <NDK-27.2.12479018>`. For a locally signed macOS package use
  `--macos-adhoc-sign`. Build the CLI against that install as directed in
  `tools/axiom-cli/README.md`, run CTest, then package and run
  `verify_macos_package.py` and the `session/test_clients.py` and
  `session/test_file_connection.py` packaged-binary tests. The native C probe
  is `verification/sdk_controller/native_headless_test.c`; the iOS Metal
  probe is `sdk/native/tests/nearhub_apple_qualification.mm`.
- Resolve Web facts with `tools/setup_build_environment.py --semantic --target
  web-wasm32 --facts-output <facts> --status`, then run
  `tools/release/build_preview.py --platform web --facts <facts> --skia
  <locked-web-skia> --build <build-dir> --output <fresh-output> --revision
  <full-source-sha> --emsdk <emsdk> --chrome <chrome>`. This is the
  non-publishing candidate build and verification path.
- Run `python3 -m tools.ci.test_mcp_sdk <sdk-zip> <full-source-sha>
  <output-dir>` for the same-source TS MCP candidate; install both the packed
  SDK and MCP and run `packages/axiom-mcp/test/installed.mjs` with its fixture
  in an independent consumer. Run `npm test --prefix packages/axiom-live`.
- Run `python3 tools/ci/protocol_package.py` for the full protocol fixture,
  package and installed-consumer path, including online and offline locked
  Semantic resolution. `python3 tools/release/protocol_package.py pack
  --output <fresh-dir> --build-number 0` creates a local-only package.
