# Command reference (generated)

Contract 0.1.0; W0 candidate, not a new SDK ABI.

| MCP command | Permission / scope | Description |
| --- | --- | --- |
| `create_board` | file-create | Create the explicitly granted target as an empty file; never replace. |
| `query_board` | file-read | Read and validate the explicitly granted target file. |
| `new_board` | draft | Start a new in-memory Scene JSON draft. |
| `open_board` | file-read | Read the authorized target into a new in-memory draft. |
| `check_source` | file-read | Compare the authorized source file bytes with the version returned by open_board; this is not an atomic replacement lease. |
| `query_draft` | draft | Read the in-memory draft, optionally filtered by object ID. |
| `patch_board` | draft | Atomically edit the draft using its current revision and complete before values. |
| `save_as` | file-create | Write the draft to the separately authorized output name, only if it does not exist. |
| `render_draft` | draft | Render an isolated draft snapshot as PNG without modifying the draft. |
| `live_targets` | discover-granted | List explicitly registered local targets and their current connection IDs. |
| `live_revoke` | revoke | Revoke this target until the server is restarted. In-flight writes can have unknown outcomes. |
| `live_read` | read | Read the selected live canvas and its complete SDK basis. |
| `live_project_basis` | read | Read a complete basis without reducing the document to Scene JSON. |
| `live_project_create_shape` | write | Create a shape in the complete document with a fresh project basis and explicit object ID. |
| `live_project_transform` | write | Transform existing objects in the complete document with a fresh project basis. |
| `live_intent_begin` | write | Begin a session-owned Runtime intent group using a fresh project basis and caller group ID. |
| `live_intent_read` | read | Read the committed batch receipts of this session-owned group with a fresh project basis. |
| `live_intent_finish` | write | Close this intent group and retain its committed receipts without undoing them. |
| `live_intent_preview` | write | Prepare a grouped transform and return value-only preview matrices without committing. |
| `live_intent_transform` | write | Commit one transform batch into the session-owned intent group. |
| `live_intent_insert` | write | Atomically insert root shapes as one batch in the session-owned intent group. |
| `live_managed_info` | read | Read the managed project identity and expected saved version; no lease is exposed. |
| `live_managed_save` | write | Save an explicitly managed project with a fresh basis and expected managed version. |
| `live_import` | write | Import with a fresh SDK basis. Inspect partial results and unknown outcomes before retrying. |
| `live_patch` | write | Patch with a fresh SDK basis. Inspect partial results and unknown outcomes before retrying. |
| `live_patch_atomic` | write | Request atomic patch only if the selected Agent advertises scene.patchAtomic. |
| `live_objects` | read | Read canonical object identities, parents, kinds and selection with optional exact filters. |
| `live_selection_subscribe` | read | Subscribe to selection observations on this MCP session; returns the initial snapshot and a bounded token. |
| `live_selection_poll` | read | Read the next observed selection delta or an explicit gap with a fresh snapshot. |
| `live_selection_unsubscribe` | read | Release a selection observation token. |
| `live_screenshot` | read | Read a PNG; this is not a durability or presentation acknowledgement. |

Draft revisions are connection-owned; Live basis is a complete SDK value from a fresh read. Never substitute one for the other.
Live incremental batches may partially commit; inspect each result and failed/remaining items. After an unknown outcome, re-read and reconcile; never blindly replay.
## CLI syntax

- `axiom scene new --output <path> [--json]`
- `axiom scene validate <input> [--json]`
- `axiom scene query <input> [--kind <kind>] [--id <id>] [--json]`
- `axiom scene patch <input> --changes <path> --output <path> [--json]`
- `axiom scene render <input> --bounds <left,top,right,bottom> --output <path> [--scale <number>] [--assets <path>] [--json]`
- `axiom project <inspect|add-shape|transform> --directory <path> --input <name> --library <path> [--resource <path>] [--output <name>]`
- `axiom mcp [--directory <absolute-directory> --target <name> [--output <name>]]`

Inputs and outputs may use `-` where supported. See tools/axiom-cli/README.md for errors, ownership and platform limits.
