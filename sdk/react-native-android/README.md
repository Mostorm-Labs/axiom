# `@mostorm/axiom-react-native-android`

Private local Demo input. Use [same-checkout preparation](../../demos/react-native/README.md). These packages are no longer published.

Android Fabric/JNI adapter package. Install it together with
`@mostorm/axiom-react-native`; `native/android` contains the matching
arm64-v8a and x86_64 `libaxiom.so` files and deterministic assets. Release
runtime libraries are stripped of debug/unneeded ELF sections.

## Optional S65 ink preview

The same Android view and session ship in the standalone Android SDK.
The host tries acceleration automatically on compatible devices. Only
`round-regular` and `round-handdrawn` qualify by default. Their base width,
color and effective opacity follow the current brush. Bind the controller to
an `AxiomCanvasView` before checking availability. The requested setting and
the actual device status are independent.

```ts
const controller = await createNativeController({
  permission: 'localSingleUser',
});
const state = await controller.androidInkPreview?.read();
```

To opt out at startup, pass `androidInkPreview: {enabled: false}`.
To stop acceleration later, call `controller.androidInkPreview?.configure({enabled: false})`.
The standard EGL preview and committed strokes continue in both cases.

### Demo calibration

The Demo uses the public configuration method to compare custom paint,
additional brush types and timing. These overrides are available in any build.
Use them in a separate test session or restore all changed fields afterward.

```ts
await controller.androidInkPreview?.configure({
  refreshStrategy: 'surface',
  brushMode: 'allInk',
  color: '#0866ff',
  opacity: 0.48,
  showDelayMs: 0,
  hideAfter: 'presented',
  hideDelayMs: 40,
});
```

| Setting | Values and default |
| --- | --- |
| `enabled` | Boolean, initially `true`. |
| `refreshStrategy` | Android only. `region` (default) temporarily takes over the S65 display. `surface` draws into the canvas texture. |
| `brushMode` | `round` for the round presets, or `allInk` to approximate any persistent writing brush. Defaults to `round`. |
| `color` | `brush` or `#RRGGBB`, defaults to `brush`. |
| `opacity` | `brush` or a number from 0 to 1, defaults to `brush`. |
| `showDelayMs` | Integer from 0 to 1000 after pen-down, defaults to 0. |
| `hideAfter` | `presented` waits for EGL acknowledgement and two subsequent frame opportunities. `lift` starts retirement when the pen lifts. Defaults to `presented`. |
| `hideDelayMs` | Integer from 0 to 1000 after the selected hide event in surface mode, defaults to 0. |

For development builds after 2.2.0.123,
`const stop = controller.androidInkPreview?.subscribe(event => updateTray(event.status))`
reports initial and changed preview state independently of document updates.
Call `stop?.()` on unmount. See the common package for failure reasons,
`recoveryCount` and notification rules. Native Android hosts can use
`AxiomAndroidSession.subscribeInkPreview` without React.

`read()` and `configure()` return the session's settings and status. `ready`
means the adapter has prepared the selected path on the attached canvas.
The firmware acquires the display only on an eligible stroke in region mode.
`unsupported` means the device uses ordinary EGL input and preview.
`unavailable` means the driver failed or its firmware version differs.
`disabled`, `detached` and
`starting` describe the remaining lifecycle states. Invalid patches reject
with `INVALID_ARGUMENT`; closed controllers reject with `CLOSED`. Settings
survive view reattachment within the session and apply to the next stroke.
Turning the feature off or switching strategies retires the active preview.
Older Android adapters omit `refreshStrategy` from the returned settings.
Only offer the strategy selector when the field is present.

To keep drawing inside the canvas, select `surface`. It schedules a texture update
when samples arrive and batches subsequent points at roughly 16 ms intervals.
It stops scheduling updates when there are no new points. The `region` path
submits dirty rectangles as the worker processes input, without that interval.

The default `region` mode requires a compatible S65 with an unrotated
3840 × 2160 primary display. Firmware failure can freeze the whole display. Pen lift,
cancellation and loss of focus request immediate release. The two hide
settings apply again on switching back to `surface`. A watchdog requests
release after 800 ms without samples or 8 seconds of continuous contact.
It cannot interrupt a blocked firmware call. The normal canvas keeps
processing the stroke when the temporary preview expires.

Only a compatible 64-bit S65 with acceleration enabled attempts to load `libAccelerateDraw.so` from
its firmware. The merged manifest declares it optional. The independent
preview paints an approximate round line; the normal Skia preview, final
material and History use the same Runtime input as an unaccelerated canvas.
