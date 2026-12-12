# `@mostorm/axiom-react-native-android`

Android Fabric/JNI adapter package. Install it together with
`@mostorm/axiom-react-native`; `native/android` contains the matching
arm64-v8a and x86_64 `libaxiom.so` files and deterministic assets. Release
runtime libraries are stripped of debug/unneeded ELF sections.

## Optional S65 ink preview

The product path opts in on compatible devices. Keep the default round pen
filter (`round-regular` and `round-handdrawn`) and follow the current brush
color, effective opacity and width. Bind the controller to an `AxiomCanvasView`
before reading the active preview status.

```ts
const controller = await createNativeController({
  permission: 'localSingleUser',
  androidInkPreview: {enabled: true},
});
const state = await controller.androidInkPreview?.read();
```

### Demo calibration

The Demo uses the public configuration method to compare custom paint,
additional brush types and timing. These overrides are available in any build.
Use them in a separate test session or restore all changed fields afterward.

```ts
await controller.androidInkPreview?.configure({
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
| `enabled` | Boolean, initially `false`. |
| `brushMode` | `round` for the round presets, or `allInk` to approximate any persistent writing brush. Defaults to `round`. |
| `color` | `brush` or `#RRGGBB`, defaults to `brush`. |
| `opacity` | `brush` or a number from 0 to 1, defaults to `brush`. |
| `showDelayMs` | Integer from 0 to 250 after pen-down, defaults to 0. |
| `hideAfter` | `presented` waits for EGL acknowledgement and two subsequent frame opportunities. `lift` starts retirement when the pen lifts. Defaults to `presented`. |
| `hideDelayMs` | Integer from 0 to 250 after the selected hide event, defaults to 0. |

`read()` and `configure()` return the session's settings and status. `ready`
requires the matching firmware and an attached canvas texture. `unsupported`
means the device uses ordinary EGL input and preview. `unavailable` means the
driver failed or its firmware version differs. `disabled`, `detached` and
`starting` describe the remaining lifecycle states. Invalid patches reject
with `INVALID_ARGUMENT`; closed controllers reject with `CLOSED`. Settings
survive view reattachment within the session and apply to the next stroke.
Turning the feature off clears the temporary layer immediately.

Only an opted-in 64-bit S65 attempts to load `libAccelerateDraw.so` from
its firmware. The merged manifest declares it optional. The independent
preview paints an approximate round line; the normal Skia preview, final
material and History use the same Runtime input as an unaccelerated canvas.
