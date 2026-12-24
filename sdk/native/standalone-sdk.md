# Axiom Native SDK

For a local macOS development install, `tools/release/build_native_sdk.py
--target macos-arm64 --macos-adhoc-sign ...` signs the completed installed
framework with an ad hoc signature and runs `codesign --verify --strict`
before writing `native-manifest.json`. Its file hashes cover the signed
framework and signature resources. This opt-in does not sign with a developer
identity or replace the release signing policy; it does not notarize the SDK.
Preserve framework symlinks and sealed resources when copying or archiving it.

Use `include/axiom/native.h` to call the existing Axiom C ABI. Use the library
and headers from the same SDK build. See `manifest.json`
for the build number, source commit, and file hashes. Third-party notices
are in `licenses/`.

## Apple

- On iOS and iPadOS 17 or later, add `axiom.xcframework` to the Xcode app
  target and select **Embed & Sign**. Xcode selects the arm64 device or
  arm64 simulator slice.
- On macOS 15 or later on Apple silicon, add `axiom.framework` to the app
  target with **Embed & Sign**.

Add the SDK's `include/` directory to Header Search Paths. For Swift, add
`#include <axiom/native.h>` to the app target's Objective-C bridging header.

## Android

The ZIP name identifies its Android ABI. Link `lib/<abi>/libaxiom.so` as a
prebuilt shared library from your NDK target and use `include/` as a header
search path. Package the library once per ABI in your app. The SDK targets
Android API 26 or later. Kotlin and Java consumers can instead include the
[`android/` Gradle module](android/README.md) from this ZIP. It packages
the matching runtime and supplies `AxiomAndroidSession` and `AxiomCanvasView`
with automatic round-pen preview on compatible devices. This path manages
initialization, JNI and the view attachment internally.

## Initialize

Call `axiom_native_initialize(NULL, 0)` on the UI owner thread, then create
the session and attach the platform view. The header documents handle
lifetime and buffer ownership. Windows also ships the runtime's ICU data.

An attached view can create text immediately using the embedded Noto Sans
Latin Regular and Excalifont Regular faces. Bundle the matching release's
`fonts/` directory with your app or make it available to your downloader.

Send `{"command":"fonts","action":"list"}` through `axiom_native_call` for
the official catalog and local readiness. Use `action:"plan"` with a `key`
to load one face, or omit the key to restore referenced fonts after snapshot
restore and Operation replay. For each pending item, stream its listed file
relative to `fonts/` and submit the bytes with `action:"bind"` and that item's
`fontId`. A null path uses the embedded bytes. The SDK validates file identity
and font decoding before binding. The plan retains 1.6.0 and 2.x IDs for
formatting. Report read progress from the host source and binding completion
from the command response.

External fonts supplied by your app still use `text/importFont`, with optional
`fallback` and a single-face TTF or OTF in the binary argument. See the
Axiom native host contract for the managed font DTOs and buffer rules.
