# React Native Android live JS consumer

This synthetic-only local consumer runs the public React Native SDK exports
inside Hermes, mounts its real Fabric canvas, and calls the actual TurboModule.
It checks one-shot import, progress, capture and reload, cancellation followed by
fresh-document retry, and two input batches. No product database is used and the
app does not request INTERNET. This is a device test, not the adjacent mocked
controller test. A previous live iOS run used the JavaScript version; Windows RN has not been run here.

Build the matching RN Android AAR and run its RN Codegen first. Stage an isolated
temporary project with compatible cached dependencies (React Native 0.83.10,
React 19.2.0, matching Metro/Babel preset, Android Gradle plugin, Hermes 0.14.1,
NDK and CMake). Set the variables below to those local artifacts; do not use a
production device or a product data directory. From the Axiom checkout:

```sh
python3 verification/sdk_react_native_live/typecheck.py \
  --node-modules "$RN_NODE_MODULES" --output "$RN_TYPECHECK_OUTPUT"
mkdir -p "$RN_PROBE/live" "$RN_PROBE/android/src/main/assets"
cp -R verification/sdk_react_native_live/android/. "$RN_PROBE/android/"
cp verification/sdk_react_native_live/js/index.js verification/sdk_react_native_live/js/app.tsx "$RN_PROBE/live/"
cp verification/sdk_react_native_live/js/{babel.config.js,metro.config.js} "$RN_PROBE/"
cp -R "$AXIOM_RN_CODEGEN_JNI" "$RN_PROBE/android/codegen"
ln -s "$RN_TYPECHECK_OUTPUT/node_modules" "$RN_PROBE/node_modules"
"$RN_NODE_MODULES/.bin/tsc" --noEmit --strict --skipLibCheck --jsx react-jsx \
  --module ESNext --moduleResolution Bundler --target ES2022 --lib ES2022,DOM "$RN_PROBE/live/app.tsx"
(cd "$RN_PROBE" && node_modules/.bin/metro build live/index.js --platform android --dev false --minify false --out android/src/main/assets/index.android.bundle)
mv "$RN_PROBE/android/src/main/assets/index.android.bundle.js" "$RN_PROBE/android/src/main/assets/index.android.bundle"
gradle --offline -p "$RN_PROBE/android" -Pandroid.useAndroidX=true \
  -PaxiomAar="$AXIOM_RN_ANDROID_AAR" -PprobeNdkVersion="$ANDROID_NDK_VERSION" \
  -PreactAndroidDir="$RN_NODE_MODULES/react-native/ReactAndroid" assembleRelease
# Sign the unsigned APK with a disposable test key, then:
adb -s "$ANDROID_SERIAL" install "$SIGNED_APK"
adb -s "$ANDROID_SERIAL" shell am start -n dev.mostorm.axiom.rnlive/.MainActivity
adb -s "$ANDROID_SERIAL" logcat -d -s ReactNativeJS:I '*:S'
```

Pass is `AXIOM_RN_JS_PASS once=1 reload=1 cancelRetry=1 append=2 progress=1`.
The JNI entrypoint registers the standard RN core module provider and the Axiom
Codegen module/component provider, mirroring normal RN autolinking. The test
runs bridgeless Fabric, so "bridge" here refers to the actual JS-to-native
TurboModule transport, not the deprecated React Native bridge implementation.

## iOS simulator

The following recipe targets an isolated iOS arm64 simulator using the
repository's `demos/react-native/hosts/ios` project. A previous iOS run passed
with the JavaScript consumer; this updated TypeScript consumer has only been
run on Android and its iOS execution remains unverified. The
following staging outline assumes an iOS Simulator Native SDK build matching
the checkout, local RN/Pods dependencies and a cached Hermes 0.14.1 debug
archive. Do not use an existing product simulator or its data. `$RN_IOS_PROBE`,
`$RN_JS_STAGE`, `$CP_HOME_DIR` and `$CP_CACHE_DIR` must all be disposable.

```sh
mkdir -p "$RN_IOS_PROBE/vendor/platform/native/apple" \
  "$RN_IOS_PROBE/vendor/platform/native/include" "$RN_IOS_PROBE/vendor/platform/src" \
  "$RN_IOS_PROBE/vendor/common/src"
cp -R demos/react-native/hosts/ios/ios "$RN_IOS_PROBE/"
cp demos/react-native/hosts/ios/{package.json,AxiomDemoGlass.mm,AxiomDemoFiles.mm} "$RN_IOS_PROBE/"
cp verification/sdk_react_native_live/ios/Podfile "$RN_IOS_PROBE/ios/Podfile"
cp verification/sdk_react_native_live/ios/AppDelegate.swift "$RN_IOS_PROBE/ios/AxiomSdkConsumer/"
cp sdk/react-native/AxiomReactNative.podspec "$RN_IOS_PROBE/vendor/platform/"
cp sdk/react-native-ios/package.json "$RN_IOS_PROBE/vendor/platform/"
cp -R sdk/react-native/apple "$RN_IOS_PROBE/vendor/platform/"
cp -R sdk/react-native/src/specs "$RN_IOS_PROBE/vendor/platform/src/"
cp -R "$AXIOM_IOS_SIM_SDK/include/." "$RN_IOS_PROBE/vendor/platform/native/include/"
cp sdk/react-native/package.json "$RN_IOS_PROBE/vendor/common/"
cp -R sdk/react-native/src/. "$RN_IOS_PROBE/vendor/common/src/"
xcodebuild -create-xcframework -framework "$AXIOM_IOS_SIM_SDK/lib/axiom.framework" \
  -output "$RN_IOS_PROBE/vendor/platform/native/apple/axiom.xcframework"
# Link read-only dependencies into this temporary app; @mostorm uses its own
# temporary directory so the shared dependency tree is not modified.
python3 - "$RN_IOS_PROBE" "$RN_NODE_MODULES" <<'PYCODE'
import pathlib, sys
root, source = map(pathlib.Path, sys.argv[1:])
dest = root / 'node_modules'
dest.mkdir()
for entry in source.iterdir():
    if entry.name != '@mostorm':
        (dest / entry.name).symlink_to(entry.resolve(), target_is_directory=entry.is_dir())
(dest / '@mostorm').mkdir()
for suffix, folder in [('', 'common'), ('-ios', 'platform')]:
    (dest / '@mostorm' / ('axiom-react-native' + suffix)).symlink_to(root / 'vendor' / folder, target_is_directory=True)
PYCODE
# Supply isolated, pre-populated CocoaPods caches and the cached Hermes archive;
# the podspec otherwise attempts a network lookup.
rm "$RN_IOS_PROBE/ios/Podfile.lock"
mkdir -p "$RN_IOS_PROBE/ios/AxiomDemoFonts" \
  "$RN_IOS_PROBE/ios/AxiomSdkConsumer/Images.xcassets/AppIcon.appiconset"
printf '%s\n' '{"images":[{"idiom":"universal","platform":"ios","size":"1024x1024"}],"info":{"author":"xcode","version":1}}' \
  > "$RN_IOS_PROBE/ios/AxiomSdkConsumer/Images.xcassets/AppIcon.appiconset/Contents.json"
(cd "$RN_IOS_PROBE/ios" && HERMES_ENGINE_TARBALL_PATH="$HERMES_DEBUG_TARBALL" pod install --no-repo-update)
xcodebuild -workspace "$RN_IOS_PROBE/ios/AxiomSdkConsumer.xcworkspace" \
  -scheme AxiomSdkConsumer -configuration Debug -sdk iphonesimulator \
  -destination 'generic/platform=iOS Simulator' -derivedDataPath "$RN_IOS_DERIVED" \
  CODE_SIGNING_ALLOWED=NO ARCHS=arm64 ONLY_ACTIVE_ARCH=YES build
(cd "$RN_JS_STAGE" && node_modules/.bin/metro build live/index.js --platform ios --dev false --minify false --out main.jsbundle)
cp "$RN_JS_STAGE/main.jsbundle.js" "$RN_IOS_DERIVED/Build/Products/Debug-iphonesimulator/AxiomSdkConsumer.app/main.jsbundle"
codesign --force --deep --sign - "$RN_IOS_DERIVED/Build/Products/Debug-iphonesimulator/AxiomSdkConsumer.app"
mkdir -p "$SIMULATOR_SET"
SIMULATOR_ID=$(xcrun simctl --set "$SIMULATOR_SET" create AxiomRNProbeIsolated \
  com.apple.CoreSimulator.SimDeviceType.iPhone-17-Pro com.apple.CoreSimulator.SimRuntime.iOS-26-2)
xcrun simctl --set "$SIMULATOR_SET" boot "$SIMULATOR_ID"
xcrun simctl --set "$SIMULATOR_SET" bootstatus "$SIMULATOR_ID" -b
xcrun simctl --set "$SIMULATOR_SET" install "$SIMULATOR_ID" "$RN_IOS_DERIVED/Build/Products/Debug-iphonesimulator/AxiomSdkConsumer.app"
xcrun simctl --set "$SIMULATOR_SET" launch "$SIMULATOR_ID" dev.mostorm.axiom.demo.ios
# Wait for the synthetic app to display PASS before taking the screenshot.
xcrun simctl --set "$SIMULATOR_SET" io "$SIMULATOR_ID" screenshot "$RN_IOS_PROBE/result.png"
xcrun simctl --set "$SIMULATOR_SET" shutdown "$SIMULATOR_ID"
xcrun simctl --set "$SIMULATOR_SET" delete "$SIMULATOR_ID"
```

Use `simctl io "$SIMULATOR_ID" screenshot ...` to inspect the app's synthetic
PASS label, then shut down and delete only the temporary simulator. The empty
font directory and icon catalog above are test-host staging conveniences; this
smoke test exercises shapes and does not qualify font rendering.

The standalone type-check above can also be run separately against a fresh
local staging of the actual package root:

```sh
python3 verification/sdk_react_native_live/typecheck.py \
  --node-modules "$RN_NODE_MODULES" --output "$RN_TYPECHECK_OUTPUT"
```

The test asserts that `NativeController.readState()` returns
`Promise<RuntimeState>` and that both pre-snapshot and restored reads can be
awaited. It preserves the existing public signature; it does not test unrelated
controller methods or prove that the development staging is a published package.
