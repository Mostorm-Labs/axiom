# Standalone Android ink check

This Java Activity consumes the released-format AAR and Kotlin stdlib without React.
Build the AAR from the matching Native SDK, then run on an unlocked device.

```sh
gradle -p verification/sdk_android_ink -PaxiomAar="$AAR" assembleDebug
adb install -r verification/sdk_android_ink/build/outputs/apk/debug/axiom-ink-probe-debug.apk
adb shell am start -S -n dev.mostorm.axiom.inkprobe/.ProbeActivity --ez s65 true
adb logcat -d -s AxiomInkProbe:I AndroidRuntime:E
```

Use `--ez s65 false` on ordinary Android. Check the new process's log for
`PASS driver=true` on supported S65 or `PASS driver=false` on fallback.
The Activity injects local stylus events into its own canvas. Window PixelCopy
samples the transient layer separately from the two EGL surfaces. Check
alpha within 3/255 and half-coverage width within 3 physical pixels to
allow for the fixed firmware texture resolution. The probe also checks
handoff, marker exclusion, opt-out, atomic validation, one commit and one
undo per stroke, and closed session rejection. Preview subscriptions check
main-looper delivery, independent JSON copies, initial notification, settings
changes without document edits, deduplication, cancellation before delivery,
idempotent unsubscribe and no callback after session close. The ordinary
device must report `deviceUnsupported` with zero recoveries. It never requests region
refresh. This does not measure physical pen latency.
