# Axiom Native SDK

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

The host supplies font files after the view attaches. Read a single-face
TTF or OTF into memory and pass the bytes with
`{"command":"text","action":"importFont"}` to `axiom_native_call`.
The response `value` contains `fontId` and `family`. Use that ID with the
existing `text/setCreationDefaults` or formatting command. For a fallback,
import the secondary face first and supply its ID as `fallback` in the
primary import JSON. Applications can use their own font files or choose the
separately distributed Demo assets. See the Axiom native host contract for details.
