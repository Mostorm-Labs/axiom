# Axiom Native SDK

Use `include/axiom/native.h` to call the existing Axiom C ABI. The library,
headers, and `assets/` must come from the same SDK build. See `manifest.json`
for the build number, source commit, and file hashes. Third-party notices
are in `licenses/` and `assets/fonts/`.

## Apple

- On iOS and iPadOS 17 or later, add `axiom.xcframework` to the Xcode app
  target and select **Embed & Sign**. Xcode selects the arm64 device or
  arm64 simulator slice.
- On macOS 15 or later on Apple silicon, add `axiom.framework` to the app
  target with **Embed & Sign**.

Add the SDK's `include/` directory to Header Search Paths. For Swift, add
`#include <axiom/native.h>` to the app target's Objective-C bridging header.
Copy `assets/` as a folder resource, preserving its `fonts/` subdirectory.

## Android

The ZIP name identifies its Android ABI. Link `lib/<abi>/libaxiom.so` as a
prebuilt shared library from your NDK target and use `include/` as a header
search path. Package the library once per ABI in your app. The SDK targets
Android API 26 or later. A Kotlin or Java app integrates the C ABI through
its own JNI layer and passes the host's native windows when attaching a view.

Copy `assets/` into the app's resources and extract it to an app-owned
filesystem directory before initializing the SDK.

## Initialize

Call `axiom_native_initialize` on the UI owner thread with the absolute
asset-directory path and its UTF-8 byte length. The public header documents
surface handles, Session lifetime, and buffer ownership.

The SDK assets contain Excalifont and the font catalog. For offline Chinese
text, extract the matching release's `axiom-font-assets.zip` into the app's
asset directory, preserving `axiom-font.otf` and `fonts/`. A host can also
read the document's resource tokens and supply matching external font bytes
through the existing resource publication command after initialization.
