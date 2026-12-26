# W10B candidate validation at 0ac061870

This is an unqualified, non-publishing local rehearsal from the clean frozen
candidate source `0ac061870dae8cadf5a372699e13a867a6c7bb25`, with SDK identity
`2.10.0.0` and Build 0. This evidence-only commit is a descendant of that
candidate source; it does not claim the packages were built from the evidence
commit. Earlier `d37e788b` artifacts and observations remain separate in
[w10b-candidate-validation.md](w10b-candidate-validation.md) and
[w10b-web-fence-diagnosis.md](w10b-web-fence-diagnosis.md).

## Retained packages

The full install directories, native manifests, logs, extracted consumers,
and the following archives are retained independently of the worktree at
`/Users/qing/orca/artifacts/axiom-w10b-0ac061870` (SHA-256 shown):

| File | SHA-256 |
| --- | --- |
| `axiom-macos-arm64-sdk.tar.gz` | `9b5a70b93114581815f293448533c11274b685838b17a16c717540369865a92b` |
| `axiom-cli-macos-arm64.zip` | `034fd3d44a070cffaafbf17b7eefc2cb0078b6cea49c7742a896799039717d2a` |
| `mostorm-axiom-react-native-macos-2.10.0.tgz` | `d52c56dff189929fa15ab53aa418bbce312757ee9db09011e15492410976a265` |
| `axiom-ios-simulator-arm64-sdk.tar.gz` | `36c5dd20c485e0624ebe6549a026321e781e29daa10a1bd8aa18b4705e345da8` |
| `axiom-android-arm64-sdk.tar.gz` | `1f23f5f94f7da1ce4ef12625be9e2c6b1c44f195597aa2e83f6bf839029520ac` |
| `mostorm-axiom-live-0.2.0.tgz` | `b9e0d14bfc98e4a5d0fe57ca78d8f8b71adba77915dc9cca07f75ef77620e9e5` |
| `protocol/mostorm-axiom-protocol-2.10.0.tgz` | `4868bc58ebef9a10e795bebcf6372c2dd33503d8b2dd9a61431b9c20e8d25a5d` |

The earlier validation of this same source retained Web and TS MCP outputs
under `/Users/qing/orca/artifacts/axiom-w10b-d37e788b`:

| File relative to that directory | SHA-256 |
| --- | --- |
| `web-assets-0ac/axiom-sdk-js.zip` | `d81d0903af8c9444c010b9e198114eabc9baa81430a462fe3ee80bf4b1ac95a2` |
| `web-assets-0ac/axiom-demo-web.zip` | `7dd3b38386eb9280a8c2ad237bc0d93868ef69dd0d29b85b5d8a9adfd9cfa8ab` |
| `mcp-candidate-0ac/axiom-mcp.tgz` | `750429434d2a4b9940bee014d9d0932eae5e1d1ddfad25209126498847b31040` |
| `mcp-consumer-0ac/mostorm-axiom-2.10.0.tgz` | `a73b911888234cbb94a67f9fe8fd241583a81153c8de78651d2a59f30ddbe483` |

The three native archives were freshly extracted and checked against every
file hash in their manifests. The macOS framework and CLI were ad hoc signed
for local testing; these signatures do not establish notarization or release
qualification. All native manifests record the frozen source, clean state,
target and Build 0. The SDK and CLI identities were independently read from
the extracted CLI manifest.

## Actual verification

- macOS arm64: the installed SDK's public C consumer created a headless
  session, wrote and queried a shape, imported an image resource and exported
  a PNG. The same consumer passed against the framework extracted from the
  macOS RN package. CLI/Native MCP passed 23 CTests, the extracted package's
  signature and restricted-environment verifier, and the packaged-binary MCP
  client and file-connection checks (`cli-ctest.log`,
  `cli-package-verify.log`, `cli-mcp-client.log`).
- iOS simulator arm64: the public-header Metal synthetic import/reload test
  passed on an isolated iPhone 17 Pro simulator, including four-object
  presentation, ten frames, snapshot reload and a 1000-object reload
  (`ios-metal-test.log`). This does not cover a physical iOS device.
- Android arm64: the native library was loaded on an isolated Android 34
  emulator. The public C headless consumer exercised creation, shape write,
  query, resources and PNG export (`android-headless-test.log` and
  `android-headless.png`). This does not cover an Android physical device.
- Live source tests passed 20 cases and 19 installed-package agent tests passed
  with a mocked controller and transport; no real host integration is implied.
  The protocol package's generated artifacts matched its authoritative schema,
  20 packaging contracts passed, and the independently installed consumer
  passed TypeScript checking, 20 native fixture round trips and unknown-field
  rejection (`protocol-consumer.log`).
- For this exact source, the earlier complete Web package/browser/Demo run
  passed, including the held-fence commit regression. TS MCP passed 29 tests,
  six contract tests and independent installed stdio creation, patch, save and
  reopen. Its source and logs remain at the earlier artifact location.
- Release packaging contracts passed 56 tests and MCP packaging contracts
  seven. Windows same-source candidate and actual DLL consumer evidence were
  being obtained separately and were not available to this validation.

Local host: macOS arm64, Xcode 27.0, Apple clang 21.0.0, Python 3.12.14,
CMake 4.0.1, Ninja 1.11.1, Node 22.14.0 and Emscripten 6.0.6 with Node
24.19.0. The Chrome tests used 159.0.8154.113; the Android NDK was
27.2.12479018 and emulator API 34; the iOS simulator used iOS 26.2. Semantic
SDK v2 release set `14e3d492c9b7f9705dcb89df8dd3f8abbddb7d1bc026bf3084de45bdc317d5ea`
resolved offline with Protobuf 36.0 and Abseil 20250512.1. Locked prebuilt
Skia SDKs were used. The exact commands and full logs are retained alongside
the output; the reproducible entry points are listed in the earlier evidence.

With a clean checkout at the frozen revision, set `OUT` to a new directory
outside the checkout and use the repository setup entry point. The following
commands are the non-publishing build and test entry points used here; the
native commands each require a fresh install directory:

```sh
python3 tools/setup_build_environment.py --core --semantic --status
python3 tools/setup_build_environment.py --semantic --target macos-arm64 --offline --status
python3 tools/setup_build_environment.py --semantic --target ios-simulator-arm64 --offline --status
python3 tools/setup_build_environment.py --semantic --target android-arm64-v8a --offline --status
python3 tools/release/build_native_sdk.py --target macos-arm64 --offline --macos-adhoc-sign --build "$OUT/native-macos-build" --output "$OUT/native-macos-sdk"
python3 tools/release/build_native_sdk.py --target ios-simulator-arm64 --offline --build "$OUT/native-ios-build" --output "$OUT/native-ios-sdk"
python3 tools/release/build_native_sdk.py --target android-arm64-v8a --offline --ndk "$ANDROID_NDK_HOME" --build "$OUT/native-android-build" --output "$OUT/native-android-sdk"
cmake -S tools/axiom-cli -B "$OUT/cli-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DAXIOM_JSON_INCLUDE_DIR="$PWD/.deps/nlohmann-json/single_include" -DAXIOM_NATIVE_SDK="$OUT/native-macos-sdk"
cmake --build "$OUT/cli-build" --parallel 4
ctest --test-dir "$OUT/cli-build" --output-on-failure
npm test --prefix packages/axiom-live
npm pack ./packages/axiom-live --ignore-scripts --pack-destination "$OUT"
python3 tools/release/protocol_package.py pack --output "$OUT/protocol" --build-number 0
python3 -m unittest tools.release.tests.test_protocol_package tools.release.tests.test_protocol_registry tools.release.tests.test_protocol_run tools.release.tests.test_protocol_workflow -q
```

The CLI package and installed consumer steps use the commands in
`tools/axiom-cli/README.md`; the native headless consumer source is
`verification/sdk_controller/native_headless_test.c`, and the iOS simulator
Metal consumer is `sdk/native/tests/nearhub_apple_qualification.mm`. Android
used a newly created local `system-images;android-34;google_apis;arm64-v8a`
AVD, pushed the installed `libaxiom.so` and cross-compiled headless consumer,
then ran it with `LD_LIBRARY_PATH` on that isolated emulator. The Web and TS
MCP commands and exact source identities are recorded in the preceding
evidence and in the retained `diagnosis/web-candidate-0ac.log` and
`diagnosis/mcp-candidate-0ac.log` files.

## Chrome shutdown and frame wait

The original held-fence frame timeout was independently reproduced and fixed
as documented in the preceding diagnosis. The original Chrome exit 2 was
distinct. The frozen verifier was tested using an explicitly labelled wrapper
that runs the real Chrome and forces its own exit to 2; in the idle controlled
case the real browser exited 0, the injected exit was 2, the verifier exited 1,
and its saved shutdown diagnostics retained the injected stderr marker
(`chrome-injected-unconditional-idle.json` and `.log`). The marker is test
injection and is not evidence of the original failure's cause.

During a separate run with native builds active, the wrapper recorded a real
Chrome child exit 2 and retained `Teardown watchdog expired; recording dump
and terminating` (`chrome-injected-unconditional-baseline.json`). Chromium's
[macOS shutdown watchdog](https://chromium.googlesource.com/chromium/src/+/HEAD/chrome/browser/shutdown_watchdog_mac.cc)
describes the watchdog mechanism, but this observation does not identify what
blocked teardown or prove the original failure had the same underlying cause.
A diagnostic-only prototype waiting for process stream closure also timed out
in another run; it was not adopted in the frozen source. Preserve these
records, treat any recurrence as a failed check, retain shutdown diagnostics
and investigate the actual hung process. Do not suppress the exit code, weaken
the assertion, or label the underlying Chrome issue fixed from a retry.
