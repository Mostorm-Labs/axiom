# Android public SDK NearHub consumer

This standalone consumer uses only a built Android AAR and synthetic data. It
imports one page, captures it with `requestBinary`, compares that snapshot with
the compatible numeric-JSON response, restores it, checks that importing the
same document again is rejected, and validates cancel/discard followed by a fresh
retry, plus one 1,000-record envelope and snapshot reload. It requires a canvas attachment and writes no
product database; the application does not request the INTERNET permission.

Use a disposable Android arm64 test device or isolated emulator, never a user
production device. Build with the matching locked Native SDK and Android AAR as
specified in `sdk/android/README.md`, then:

```sh
gradle --offline -p verification/sdk_android_nearhub -PaxiomAar="$AXIOM_ANDROID_AAR" assembleDebug assembleRelease
adb -s "$ANDROID_SERIAL" install verification/sdk_android_nearhub/build/outputs/apk/debug/axiom-nearhub-sdk-consumer-debug.apk
adb -s "$ANDROID_SERIAL" shell am start -n dev.mostorm.axiom.nearhubverification/.MainActivity
adb -s "$ANDROID_SERIAL" logcat -d -s AxiomBinaryProbe:I '*:S'
```

The release APK is unsigned; to exercise its R8 configuration, align and sign it
with a disposable test key before installing it on the isolated device. A passing
run logs `PASS import=1 binarySnapshotMatchesLegacy=true reload=1 duplicateRejected=true cancelRetry=true large1000=true`.
The release build runs R8, and the signed release runtime exercises JNI's
response-class keep rule. Running
this consumer is not a substitute for iOS, Windows or React Native qualification.
