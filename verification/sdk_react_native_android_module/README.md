# React Native Android native-module smoke test

This synthetic-only, standalone Android consumer instantiates the packaged
`AxiomNativeModule`, calls its React Native native-module methods using RN's
`Promise`/`ReadableArray`, attaches a real Axiom canvas, and checks an import,
progress, and resulting object count. It uses an internal test reflection only
to attach the canvas to the module-created session. **It does not initialize a
React JS runtime, exercise the JS-to-native bridge, or qualify the controller.**

Use a disposable arm64 emulator; the app does not request INTERNET. Supply the
built React Native package Android AAR and an offline Gradle cache containing its
matching React Android version:

```sh
gradle --offline -p verification/sdk_react_native_android_module \
  -Pandroid.useAndroidX=true -PaxiomAar="$AXIOM_RN_ANDROID_AAR" assembleRelease
# Sign the unsigned release APK with a disposable test key, then:
adb -s "$ANDROID_SERIAL" install "$SIGNED_APK"
adb -s "$ANDROID_SERIAL" shell am start -n dev.mostorm.axiom.nearhubverification/.MainActivity
adb -s "$ANDROID_SERIAL" logcat -d -s AxiomRNProbe:I '*:S'
```

A successful result contains `PASS nativeModuleOnce=true progress=true
canvas=true objects=1; no JS runtime`. End-to-end React JS, streaming,
cancel/retry, snapshot/reload and additional platform bridges require separate
real React Native application tests.

For a separate, platform-independent **mocked** test of the public TypeScript
controller's one-shot fragmentation, multiple appends, progress and cancellation,
install a compatible TypeScript in the test environment and run from the repo:

```sh
node verification/tests/react_native_nearhub_mock.cjs
```

That mock makes no claim about Android/iOS/Windows native bridge execution.
