# Session navigation controls

Check `readBuildInfo().features.panConstraint === 1` and
`features.canvasBounds === 1` (JSON command `version`) when mixing SDK versions.
The existing v1 control transport, threading, non-reentrancy, target stamps,
queue order, error and receipt rules apply. Await success before relying on the
new policy. A control receipt does not imply presentation or persistence.
The annotation overlay rejects these commands as unsupported.

## Web Runtime, Controller and React Native including RNW

```js
// A vertical scroll with a fixed world width
await runtime.setCanvasBounds({x: 0, width: 800});
await runtime.setPanConstraint({horizontal: false, vertical: true});

// A finite sheet with both directions enabled
await runtime.setPanConstraint({horizontal: true, vertical: true});
await runtime.setCanvasBounds({x: -100, y: 20, width: 1600, height: 1200});

// Clear both extents
await runtime.setCanvasBounds({});
```

Both flags are required booleans. By default both are true. Enable just one
to allow horizontal or vertical scrolling, or disable both to freeze both
translations. Scale remains adjustable. Each transition to false records that
axis's current logical pixel translation. Enabling an axis starts from the
current position. Changes during a pinch establish a new gesture baseline.

Each bounds call replaces the previous rectangle. Origins default to zero.
An omitted width or height leaves that axis infinite. For example,
`{height: 600}` allows infinite horizontal scrolling. Use finite world units
representable as floats. Supplied dimensions must be positive and the scaled
endpoints must fit the camera range. Invalid values fail without replacing
the policy. Fresh sessions start infinite. Configuration survives surface
resize and reattachment, stays local to the session and creates no undo,
document, snapshot or synchronization changes.

The camera maps world coordinates to logical pixels by scaling then translating.
On each axis with origin O, extent E, viewport length V and zoom Z, translation
stays between V − (O + E) × Z and −O × Z. When E × Z ≤ V the sheet is centered.
The controller projects the locked offset onto this interval, restoring the
original offset when it fits again. Unlock before clearing bounds to retain
the corrected position. A hand drag, wheel, trackpad, touch, pinch, panBy,
zoomAt, fit or surface resize follows the same rule. Fit retains its normal
scale calculation. An axis lock or boundary can prevent full target visibility.
Zoom anchors apply on free axes up to the edge. A blocked pan succeeds without
moving the camera. To reset navigation, enable both axes and clear bounds.
This leaves the current view in place. Content outside the rectangle is still
editable and exportable. Drawing, erasing, importing and dragging objects use
the full inverse camera transform.

## Android Kotlin and JNI

```kt
session.setCanvasBounds(width = 800f)
session.setPanConstraint(horizontal = false, vertical = true)
session.setCanvasBounds(1600f, 1200f, -100f, 20f)
session.setCanvasBounds()
```

Inspect each returned JSON reply for success. Invalid Kotlin numeric arguments
can throw IllegalArgumentException before JNI dispatch.

## Native C and C++ on iOS, iPadOS, macOS and Android

Use the existing session on its owner thread. Swift hosts can use the same
calls via the framework C header. For each request, check the status, copy
and inspect the UTF-8 JSON reply with `axiom_native_buffer_copy`, then release
the handle with `axiom_native_buffer_release`. Request bytes are borrowed for
the call only. No binary input or extra token is required.

```c
const char lock[] = "{\"command\":\"control\",\"kind\":\"panConstraint\",\"horizontal\":false,\"vertical\":true}";
const char sheet[] = "{\"command\":\"control\",\"kind\":\"canvasBounds\",\"width\":800}";
axiom_native_buffer result = 0;
int status = axiom_native_call(session, lock, sizeof lock - 1, NULL, 0, &result);
// Process and release result before reusing it for sheet.
```

## Windows DLL

Pass the same JSON to the C ABI. Copy and release returned handles using
`axiom_buffer_copy` and `axiom_buffer_release`.

```c
axiom_buffer json = 0, bytes = 0;
int status = axiom_call(runtime, sheet, sizeof sheet - 1, NULL, 0, &json, &bytes);
```

The caller-side C++ wrapper uses the same transport.

```cpp
runtime.setCanvasBounds(800.f);
runtime.setPanConstraint(false, true);
runtime.setCanvasBounds(1600.f, 1200.f, -100.f, 20.f);
runtime.setCanvasBounds();
```
