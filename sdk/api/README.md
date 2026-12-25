# Axiom shared control contract

DOM/React-free DTOs and async `Controller` for Web and React Native. This source
package is not published until the native release is qualified. The existing Web
`Runtime` API remains available; use additive `createController` for portable UI.
Every owner-dependent call returns a Promise. A command resolves after canonical
apply, separately from platform presentation, local durability and cloud sync.

When `readBuildInfo().features.objectHierarchy === 1`, `readObjectHierarchy()` returns a caller-owned, generation-fenced canonical
identity projection including hidden and nested objects (up to 4096). Each
entry has its parent ID or null, kind, parent-local transform, and whether it is
directly selected; the response also carries the selection revision. Entries
are in identity order, not stacking order, and do not contain world bounds or
object content. It rejects when the owner cannot provide the complete result.
Use the existing `readSceneBasis()` and `transformObjects()` generation fence
for edits. The SDK does not infer persistence from a Runtime commit.

IDs are full 128-bit hexadecimal strings, uint64 revisions are decimal strings,
and owner-bound tokens must be returned unchanged to their originating Controller.
Byte inputs are copied on admission. Returned bytes are caller-owned. Native
pointer/contact and surface APIs are intentionally absent from this contract.

For a Section title editor, read the projected title frame from `readSection(id)`.
Use `setSectionTitleEditor(id, mode, selectionRevision)` with `inline` for an
on-canvas editor or `panel` for a property field. Release it with `closed` and
the same selection revision. Focus affects only the local view. Submit the
finished text through `renameSection`. Section creation, wrapping and renaming accept
up to `readSection(id).titleMaxCharacters` Unicode code points on one line.

Call `readBoardOverview()` to read the committed scene generation, visible
content bounds in world coordinates, and the current document's Section IDs and
titles. The returned values belong to the caller. A null bounds value denotes an
empty scene when `available` is true. An unavailable summary has no bounds or
sections and can be retried after scene projection catches up. Callers can pass
the returned generation and bounds to `exportImage` to make a minimap thumbnail.
The query does not alter selection, camera, text editing, or the document.

The camera accepts positive absolute zoom targets and clamps them to 10%–300%.
Point-anchored zoom and fit-to-content, selection or object share these limits.

## Eraser and ink-only clear

With `features.clearInk === 1`, `readState()` reports `eraserDiameter` in logical
pixels and `inkStrokeCount` for the entire active document. Choose an eraser tool
and use `setEraser({mode:2, diameter:40})` for partial erase or mode 1 for
whole-object erase. Changing modes alone retains the diameter.

`await controller.clearInk()` removes committed vector and dab strokes in one
undoable operation, preserving other content. An empty document is a no-op.
Wait for active contacts and pending edits to finish. Protected ink or a delete
cascade affecting another object rejects the entire clear.

## Connector commands

The Controller exposes `createConnector`, `readConnector`, `readConnectorDefaults`, `setConnectorRouting`, `setConnectorDecoration`, and `setConnectorEndpoint`. Read the connector generation before setting an endpoint. Supply one side and a connector-local point or an attachment by object ID. One successful edit produces one operation. Both the anchor route and visible route are read-only coordinate arrays. The Controller copies values across the transport boundary. See the Web SDK documentation for the shared endpoint and receipt contract.

## Canvas fonts

The async Controller exposes `fonts.list()` for the built-in and downloadable
faces. Use `fonts.load(key, options?)` to get a ready `fontId` for formatting.
Use `fonts.load(options?)` after recovery and replay to bind the document's
referenced fonts. The shared DTOs include `FontLoadProgress` and
`FontRestoreResult`. Platform SDKs configure the external asset source.
