# Axiom Android canvas

Use the Android module in the matching Native SDK ZIP. It requires API 26+,
JDK 17, compile SDK 36, NDK 27.2.12479018 and CMake 3.22+. Keep `include/`
and `lib/<abi>/libaxiom.so` alongside `android/`. A development checkout can
set `-PaxiomNativeSdkRoot=/absolute/path/to/unpacked-sdk`. Only build for ABIs
in that directory.

Add the module to the application's Gradle settings and depend on it.

```groovy
// settings.gradle
include ':axiomAndroid'
project(':axiomAndroid').projectDir = file('vendor/axiom/android')

// app/build.gradle
dependencies { implementation project(':axiomAndroid') }
```

Alternatively run `gradle -p vendor/axiom/android assembleRelease` and use
the resulting AAR with the Kotlin standard library (2.1.20). Both options
include the JNI adapter and native runtime. Include them once per app.
The Axiom React Native Android package already builds this host.

## Kotlin and Java

For the optional NearHub legacy page importer, use
`AxiomAndroidSession.create(context)` so temporary files remain under the
application's private cache directory. `beginLegacyImport` accepts source
envelopes in order and `importLegacyJson` is the one-page convenience method;
keep each byte array unchanged until its completion callback. Cancellation or
failure requires discarding the staging session. The host owns decoding,
snapshot persistence and resources. See the NearHub import integration guide.

For large snapshots or other commands with binary results, use
`session.requestBinary(requestJson)` and inspect `response.json` for `ok`.
The caller-owned `response.bytes` is the binary payload; it is empty if the
command produced none. This avoids the numeric JSON array produced by the
compatible `request` method. Both calls must use the owner/UI thread, and
capturing a snapshot is not the same as persisting it.

Create, bind, call and close on the Android main thread. The view owns the
two EGL surfaces, MotionEvent routing, frame callbacks and optional firmware
overlay. Use a hardware-accelerated window.

```kotlin
import dev.mostorm.axiom.AxiomAndroidSession
import dev.mostorm.axiom.AxiomCanvasView
import org.json.JSONObject

val session = AxiomAndroidSession.create() // or create(optionsJson, snapshotBytes)
val canvas = AxiomCanvasView(activity)
canvas.setSession(session)
activity.setContentView(canvas)

// After attachment
val preview = session.readInkPreview()
val state = JSONObject(session.request("""{"command":"state"}"""))

// Optional product opt-out
session.configureInkPreview(JSONObject().put("enabled", false))

// After finishing edits and draining any data custody queue
canvas.setSession(null)
session.close()
```

`create()` generates an independent document ID. To supply an ID, use 32
lowercase hexadecimal digits with at least one nonzero digit in `documentId`.
Restore needs the original ID and matching snapshot metadata. Use one live
view per session. Surface creation is asynchronous. Ordinary requests can
return `{"ok":false,"code":"NOT_ATTACHED"}` until the surfaces are bound.
Check the JSON reply before using `value`. For reattachment, unbind the old
view first. Detachment preserves content, undo history and preview settings.
`close()` is idempotent. A pending edit or data handoff may prevent close.
Resolve it on the same session before retrying.

Inputs are borrowed only for the synchronous call. The native host copies the
bytes it needs. Callers own returned strings and JSON snapshots. Keep full IDs
and generation strings intact. Invalid startup options and malformed or
out-of-range preview patches throw. Wrong-thread and closed-session access
throw `IllegalStateException`. SDK command rejections use the existing JSON
error envelope. A successful preview configuration changes no document data.

## Touch policy

After attachment, opt into separated pen and finger input or smart palm erasing
for new contacts on this session. Inspect `ok` before reading `value`:

```kotlin
val result = JSONObject(session.setTouchPolicy(JSONObject()
  .put("penFingerMode", "separated").put("palmMode", "smartEraser")
  .put("palmEraser", JSONObject().put("mode", "followTool"))))
val current = JSONObject(session.getTouchPolicy())
val restored = JSONObject(session.resetTouchPolicy())
```

Smart erase requires an explicit `localSingleUser` permission context. The host
reports contact geometry only when both Android touch axes are available; the
Runtime uses logical screen pixels and experimental thresholds. Calibrate on
the target device. Settings are per session and do not enter the document.

## Canvas fonts

Noto Sans Latin Regular and Excalifont Regular are ready at view attachment.
Use the context-based session factory to read the matching release's
`fonts/` directory from your app's packaged assets, or provide a
`FontAssetProvider` when creating the session for a different stream source.

```kotlin
val session = AxiomAndroidSession.create(context)
canvas.setSession(session)
// Once the view is attached:
val choices = session.fonts.list()
session.fonts.load("noto-sans-cjk-sc") { progress ->
  updateFontProgress(progress)
}.thenAccept { font -> setCanvasTextFont(font.fontId) }
// After restoring a snapshot and replaying Operations:
val restore = session.fonts.load()
```

Call the API on the main looper. The SDK reads streams in the background,
delivers progress on the main looper, then validates and binds the bytes.
The returned future completes after binding. Loading by key prepares a face
for formatting. Loading without a key restores the referenced 1.6.0 and 2.x
font IDs and their required fallbacks. The result lists newly bound faces and
per-ID failures. Custom fonts use the existing `text/importFont` request.

## Acceleration

With no options the SDK tries direct region refresh on a 64-bit arm64 S65 with
the supported built-in driver (`AML311D2 1.0.0_1.0.2`). The app needs no
vendor signing key or bundled driver. Ordinary devices and incompatible
firmware continue through the regular EGL surfaces. Styluses and narrow S65
pen contacts are eligible. Multi-touch remains available for navigation.

`readInkPreview()` and `configureInkPreview(JSONObject)` return
`{settings, status, reason, recoveryCount}`. A patch changes only supplied fields. `enabled` records
intent. `ready` means the layer is initialized. Other states are `unsupported`,
`unavailable`, `disabled`, `detached` and `starting`. To opt out at creation,
pass `{"androidInkPreview":{"enabled":false}}`.

### Preview events

```kotlin
val watch = session.subscribeInkPreview { value ->
    val ready = value.getString("status") == "ready"
    showPreviewHint(ready, value.getInt("recoveryCount"))
}
// On the main thread when unbinding the UI
watch.close()
```

This development addition follows SDK 2.2.0.123. The main looper posts
the initial value, then only changed snapshots. Each observer owns its JSON
copy. Short transitions can coalesce, including during view replacement.
`reason` is `deviceUnsupported` or `driverUnavailable` on fallback and JSON
null otherwise. Unsupported hardware stays `unsupported` even on opt-out.
`recoveryCount` counts transitions back to readiness after a driver or layer
failure in this session. A normal attach or an ordinary toggle adds nothing.
The adapter does not force a driver restart. Host readiness alone says
nothing about admission of an individual contact.

Register and close on the main thread. There are up to 64 observers per
session. A throwing observer is removed and logged. Closing the returned
`AutoCloseable` is idempotent. Session close removes all observers and
cancels queued notifications. React Native uses the same snapshot via the
controller event pump. The NDK alone has no Java layer or callback.

| Field | Default | Calibration options |
| --- | --- | --- |
| enabled | true | true or false |
| roundSkiaPreview | true | Set false to skip duplicate live Skia draws only while the S65 layer is displaying a round pen. Other pens and normal fallback keep Skia. |
| brushMode | round | round or allInk for persistent brushes |
| color | brush | brush or #RRGGBB |
| opacity | brush | brush or a number from 0 to 1 |
| showDelayMs | 0 | integer from 0 to 1000 |
| hideAfter | presented | presented or lift |
| hideDelayMs | 0 | integer from 0 to 1000, applied in surface mode |
| refreshStrategy | region | region (direct refresh) or surface (canvas-local preview) |

`round-regular` and `round-handdrawn` are the default eligible presets. The
adapter samples brush color, effective alpha (color alpha × opacity) and
base width at ink admission. Width follows zoom and display density. Speed,
pressure and taper remain part of the Runtime stroke. Disabling acceleration
retires the preview. To clear a paint override, pass `"brush"`.

On compatible S65 firmware the default `region` mode temporarily takes over
the unrotated 3840 × 2160 primary display. It requests release at lift.
Firmware failures can freeze the display. To keep preview inside the canvas,
pass `{"androidInkPreview":{"refreshStrategy":"surface"}}` at creation.
In `surface` mode the default handoff waits for the committed frame and
two display opportunities. The two hide settings apply only in this mode.

See [session navigation](../../docs/planning/sdk/viewport-navigation.md) for axis locks and optional canvas bounds.
