# Scene JSON v1 authoring details

These mappings describe the #194 candidate at revision `1c7ab804ea350bda6ef9f622a8a8c05bc547529e`. Check the matching SDK contract and schema on other revisions. In the repository, port order is documented in `sdk/web/README.md` (`setConnectorEndpoint`); routing and marker names are in `runtime/semantic/include/canvas/semantic/object_content.hpp` and `property_value.hpp` respectively. The latter are implementation evidence, not a new public ABI.

| Connector field | Value | Meaning |
| --- | --- | --- |
| port | 1 / 2 / 3 / 4 | top / right / bottom / left of target, in its local coordinates |
| routing | 1 / 2 / 3 | straight / orthogonal / curved |
| startMarker or endMarker | 1 / 2 / 3 / 4 / 5 | none / arrow / open arrow / circle / diamond |

For left-to-right shapes, use start `{objectId: leftShapeId, port: 2}` and end `{objectId: rightShapeId, port: 4}`, `routing:1`, `bend:0`, `startMarker:1`, `endMarker:2` for an arrow pointing to the right shape. The example uses this arrangement. The geometry is derived by the Runtime: it can change as targets move. An endpoint `{point:[x,y]}` is connector-local, not bound to an object. For a transformed connector, map local points through its transform. Do not assert that a particular route is unobstructed without inspecting the actual host.

## Determine the import font without guessing

In the #194 implementation, programmatic Scene text creation uses `initialTextFont`, checked against the JSON `fontId`; this is distinct from the interactive text creation default. `text.readCreationDefaults()` returns `{font,color}`; its font may be `null`, and even a non-null value or `text.setCreationDefaults()` does **not** establish the font used by Scene import. `text.fonts()` exposes resource catalog entries (`id`, `family`, status and diagnostics), not glyph coverage or a guaranteed Scene import selection. `fonts.list()` and `fonts.load(key)` describe/bind managed fonts, but loading or setting interactive defaults is not proof that #194 Scene import will use a requested face.

Use a disposable document/Runtime configured the same way as the intended target. Through its public SDK create a probe text object, then read it back:

```js
const interactiveDefaults = await runtime.text.readCreationDefaults();
const catalog = await runtime.text.fonts();
const probe = await runtime.createTextObject({x:0, y:0, width:160, content:'Font probe'});
const plain = await runtime.readPlainText(probe.objectId);
const sceneFontId = plain.fontId;
// Verify the catalog and host resources are ready; do not infer glyph coverage.
```

`await` also works with synchronous Web reads; the portable controller reads asynchronously. The probe is a real commit: use only a disposable target, and avoid copying its basis to the intended Runtime. Confirm configuration and actual import in a matching disposable target with the selected `sceneFontId`; the sample's fixed ID is only valid where it matches. If the original file names a different font, stop and report the mismatch; do not silently replace it or modify existing text. Use a fresh basis and inspect all results, because an import can have committed earlier objects before a text rejection. If a host cannot establish an equivalent target, lacks the font, or rejects the expected ID, stop and ask the host owner for matching resources or a supported workflow. A catalog entry or successful import is not evidence that required characters render correctly.

For the requested actual text, confirm glyph coverage and any permitted fallback through the host's font resources and visual rendering in the target environment. Do not replace characters, transliterate, or claim coverage based on a family name or sample English. If coverage is missing or cannot be checked, preserve the original text, report the limitation, and stop rather than guessing a font ID. Font loading, recovery and fallback are host/SDK responsibilities; importing another font or changing interactive defaults alone cannot override #194's Scene import check. If the desired font or formatting is outside the supported Scene subset, use a separately authorized host workflow or defer the request.

## Moving shape and label

A node's shape and text are separate roots. After identifying both IDs, export fresh state and patch only one object at a time with its full `before`, translated `after`, and the matching basis. Check the result, then export again before the second patch. If the first succeeds and the second rejects or has an unknown outcome, stop, read a fresh export, inspect both objects and their bindings, and report the committed first move and remaining work. Reconcile with the user before retrying or reversing; the two commits are not atomic. Recheck untouched objects and bound connectors after both succeed.
