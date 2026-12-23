# Programmatic canvas capability inventory (#193)

Working inventory, not a public contract or verification report. The inspected
base is `b50709eb54eb6049ec5739fe364f78d89b2953c8`; this list describes source
declarations and adapters at that revision, not a tested SDK package. Native
below means the shared native Session transport and the caller-side API, not a
claim of Windows DLL or other platform qualification. Compare
`sdk/web/axiom.d.mts`, `sdk/api/axiom.d.mts`,
`sdk/api/internal/transport.mjs`, and `sdk/common/session.cpp`.

| Capability | Web and native source status | Remaining evidence or gap |
| --- | --- | --- |
| Whole stroke | Brush selection/configuration exists; input remains interaction-driven. | No public explicit samples-and-brush submission was found. |
| Partial erase | Tool selection and interactive erase exist. | No public document-coordinate erase-path command was found. |
| Shapes | `selectShape` selects an interaction tool. | No direct native shape creation command was found. |
| Text | `text.create`, `replace`, `edit`, and `finish` exist. | These are editing-session operations; creation and ID-targeted update without changing the session remain to be established. |
| Connector | `createConnector`, `readConnector`, and endpoint/routing commands are exposed. | Exercise binding, movement, reconnect, and persistence against real objects. |
| Sticky | `createSticky` takes position and returns an ID. | Verify editable content and persistence without disturbing user state. |
| Image | `importImage` and `replaceImage` exist. | Import has no bounds parameter; verify replacement targets and resource durability. |
| Table | `table.create`, `read`, row/column commands and `setCellStyle` are exposed. | Text `edit` selects a target and opens a session; session-independent cell text updates need investigation. |
| Object operations | `readBoardOverview`, selection transforms/order/delete/group and stamped multi-property APIs exist. | Establish complete query and ID-targeted operations without changing selection. |
| VectorPath | `createVectorPath` and `readVectorPath` are declared in both transports. | #184 reports restored data but unqualified Web display; display and export need same-build verification. It is not native ink. |
| View | `panBy`, `zoomAt`, `fitContent`, `fitObject` are exposed. | These are view commands, not document mutations. |
| Laser | Transient laser brush selection/configuration is documented; input is interactive. | No public whole-trail command was found; its trail is not a document operation. |
| History/data | Undo/redo, operation subscription, data custody and snapshot methods exist. | A commit is not a presentation or Axis durable receipt; verify each independently. |

The owning path for new commands is the shared editing Runtime and existing
operation/history publication path, with DTO and validation adaptation through
the public facade and Session. Do not drive pointer sessions, alter the active
tool or selection, or manufacture operations in an SDK wrapper. In particular,
the current `beginBrushSession` captures active ink settings and creates preview
state; exposing it directly would not satisfy an independent brush request.
`partialEraseTargets` and `applyEraserCommit` are existing internal geometry and
history paths, but their current call sites assume interactive state. A new
command must preserve admission, precise hit/no-op behavior and cleanup.

No code or package tests were run for this inventory. Feature flags and source
declarations alone are not evidence that Web rendering, native ABI packaging,
Axis durable recovery or screenshots pass.
