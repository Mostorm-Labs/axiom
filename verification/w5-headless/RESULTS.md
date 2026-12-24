# W5 Headless Runtime: first increment

The W4 baseline is `a90d1514c7e544c2c33c4e5cbc2f61b1885fb012`.
This increment adapts the existing CPU offscreen Session implementation from
`6fb3b3be8901e0a413834ec488090d85f147d63f` to that baseline. It is not a
completed W5 handoff, storage implementation, or acceptance report.

On macOS arm64, a local SDK 2.9.0.0 Build 0 development build used the locked
Semantic SDK Store and prebuilt Skia SDK. The Semantic resolver also succeeded
offline. The installed framework exported both new C functions; its install
contained no standalone archives or private `canvas` headers. The C consumer
below passed against the installed framework, exercising a real Runtime, CPU
PNG output, shape readback, resource import, bounds, owner-thread and handle
rejection. The existing Live Agent's 17 simulated-controller tests and the
five release-version identity tests passed. This is not browser, MCP, restart,
durable recovery, cross-platform or production qualification evidence.
An additional Python C ABI consumer imported an image, captured an SDK Snapshot,
closed the first Session, restored another Session, and explicitly republished
and compared its image bytes. This synthetic in-memory roundtrip uses a fixed
test frontier and is not process-restart or storage durability evidence.
The private native Node Controller adapter also passed a real SDK test for
Scene import/read, PNG export, stale and foreign basis rejection, and Snapshot
restore after closing its first owner process. Its subprocess transport has no
subscriptions and is not yet an installed consumer API or an MCP host.

```sh
python3 tools/release/build_native_sdk.py --target macos-arm64 \
  --build out/w5-native-build --output out/w5-native-sdk --offline
clang -std=c11 -pthread -Iout/w5-native-sdk/include \
  verification/sdk_controller/native_headless_test.c \
  -Fout/w5-native-sdk/lib -framework axiom \
  -Wl,-rpath,"$PWD/out/w5-native-sdk/lib" -o out/w5-native-headless-test
out/w5-native-headless-test out/w5-native-headless.png
python3 verification/w5-headless/roundtrip.py out/w5-native-sdk
AXIOM_W5_NATIVE_SDK="$PWD/out/w5-native-sdk" node --test verification/w5-headless/controller.test.mjs
python3 -m unittest tools.release.tests.test_version_identity
```

The install path must not already exist. Resource custody, durable snapshots,
explicit exclusive browser/Headless handoff, and Gateway integration remain to
be implemented and verified. Scene JSON remains a limited interchange view,
not a complete document or a persistence format.
