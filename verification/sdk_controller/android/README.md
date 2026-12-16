# Android RN input regression

`CanvasInputInstrumentation.java` runs inside an external React Native consumer
using the matching staged Axiom package. It finds the actual Fabric canvas and
dispatches Android `MotionEvent`s through its real View/JNI/Runtime path.
Single-finger `MotionEvent.obtain` uses Android pointer ID 0. Runtime reserves
zero as invalid, so omitting the Host's identity mapping must fail the first
contact assertion. It checks the stroke commit and its presentation receipt,
Undo/Redo, cancellation, and ID reuse. Resizing the attached canvas twice with
the same Android windows must preserve the camera and document.
The fallback test checks that both native ink delays accept 1000 ms, survive
strategy changes, and reject 1001 ms without applying any part of the patch.

The Demo checks the 1080p startup ceiling and reports `initialResolution`
and `customResolution` in the instrumentation result. It exercises native
pixels, portrait and landscape fits, smaller windows, presets and custom
limits. Invalid, stale and mid-stroke changes must fail. The test changes
the limit again before undoing the first stroke to verify history survives.
It also checks the shared Skia hold starts at zero, accepts 1000 ms, and
survives canvas resizes and Android acceleration changes. The result includes
`skiaHoldMs`.

The test reads the Android RN Demo's startup settings and initial pen width
variation before changing them. It expects acceleration on, `region` refresh,
round Skia preview on, pen size 4, zero thinning and whole-object erasing. It explicitly switches to `surface`
before sending input so automation never takes over the physical display.

On a compatible S65 add `-e requireSurfacePreview true` to the instrumentation
command to check driver readiness and replay three stylus strokes. The S65
layer must report coverage only after its first texture update, only for the
round pen with the Skia preview disabled. The same pen with both layers on
and a marker in `allInk` mode must keep their ordinary previews. Use the
[standalone consumer](../../sdk_android_ink/README.md) for
separate overlay pixel checks without React.

This is synthetic on-device regression evidence. It does not establish physical
touch, visible preview/canonical pixels, latency, IME or platform qualification.
Private reflection is confined to the test for reading the existing Session
state; no inspection API or business input shortcut is added to the SDK.

The [managed Android RN Demo](../../../demos/react-native/README.md#running-the-android-demo)
already includes this directory in its androidTest source set. After preparing
the host, run the build commands from `demos/react-native/hosts/android`.
For another RN Android consumer with bundled Release JS, copy this Java file into its
`android/app/src/androidTest/java/dev/mostorm/axiom/verification/` directory.
Configure the **consumer** (not the distributed SDK):

```groovy
android {
    testBuildType "release"
    defaultConfig {
        testInstrumentationRunner "dev.mostorm.axiom.verification.CanvasInputInstrumentation"
    }
}
```

The test uses Android's built-in Instrumentation and the consumer's actual RN
and Axiom dependency, without another test framework. Build and run from the
consumer, selecting only an ABI supplied by its matching native package:

```sh
cd android
./gradlew :app:assembleRelease :app:assembleReleaseAndroidTest \
  -PreactNativeArchitectures=arm64-v8a
adb install -r app/build/outputs/apk/release/app-release.apk
adb install -r app/build/outputs/apk/androidTest/release/app-release-androidTest.apk
adb shell am instrument -w \
  <consumer.applicationId>.test/dev.mostorm.axiom.verification.CanvasInputInstrumentation
```

Require `status=SYNTHETIC_VIEW_JNI_RUNTIME_PASSED` and
`INSTRUMENTATION_CODE: -1`. The `adb` process exit code alone is not the test
result. With the broken zero-based mapping, the expected failure is
`Android pointer ID 0 did not enter Runtime`. Installation/instrumentation
restarts the test app and its in-memory document; run this before the separate
manual touch checklist and retain those results independently.

On an ordinary Android device or emulator, also pass `-e androidInkPreview true`
to `am instrument` and require `inkPreview=ORDINARY_ANDROID_FALLBACK_AND_EGL_HANDOFF_PASSED`.
This covers the brush eligibility modes, session settings, fallback and the
canonical frame acknowledgement for two consecutive strokes.
