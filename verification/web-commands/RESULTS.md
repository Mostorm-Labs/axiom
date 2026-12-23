# W1 Web commands: compatibility and verification

W0 baseline `95caf0ad6f006af6800c8af7c4d6f33025e17d88`; W0 contract
`0.1.0` and `verification/command-contract/cases.json` remain unchanged.
The Web root exports `createWebCommandClient`, its public types, and a
host-supplied Controller route. Runtime remains the sole document, Operation,
selection and History owner. No native CLI, MCP, network server or new semantic
schema is required by the Web client.

| Concern | Web mapping and limits |
| --- | --- |
| W0 Live | `live_read`, `live_import`, `live_patch`, `live_patch_atomic`, `live_screenshot` map to the matching Controller calls. `batch` is patch convenience. The generated W0 schema projection checks target, basis and outer values; SDK Scene validation adds stricter semantic checks. Web additionally rejects unrecognized request fields. |
| C1 draft | C1's MCP descriptor advertises arbitrary change items, but its handler validates action and before/after; W0 requires object items. Draft patch is atomic and permits ordered repeated IDs; Live patch rejects duplicate IDs and may partially commit. Draft revision and Live basis have different owners and cannot be substituted. File tools and isolated draft rendering are not Web commands. |
| P0 Live | P0 advertises `z.any()` for basis/scene and arbitrary change items. Web requires the W0 object shapes and validates Scene JSON. Both require the complete fresh read basis, consume it on a dispatched write, fence concurrent calls, and never replay unknown writes. Web screenshot returns owned PNG bytes rather than RPC base64. |
| P1 | Latest locally available integrated branch `4a79a7922decfc804553915eaea5e818b4ca4e8c`; candidate policy `PAIRING-CONTRACT.md`: verified device identity, separate board grant and exact current route, rechecked for every dispatch. Web delegates the policy to a trusted host callback; it implements no pairing, authenticated transport, persistent revocation or remote security boundary. |
| C2 | Latest locally available interface snapshot `2ffc438805f3953b6971c4d71446b84ddb2b6198` (`native-mcp-c2-live`), with authenticated connection, staged activation, route selection and policy rechecks. Web offers direct in-process registration, not the C2 transport/registry. Exact final C2 response and capability mapping remain to be compared; no C2 worktree was changed. |
| Data | A Runtime receipt is not presentation, disk or Axis acknowledgement. Image bytes and DTOs are owned copies. An unknown result requires fresh read and deliberate reconciliation; read does not prove an older admission stopped. |

W1 does not expose draft file commands or claim Windows, Android, iOS, P1 TLS,
C2 transport, persistence, real input or production qualification. C3 should
compare the final C2 public registry/error contract and capability negotiation,
qualify the actual authenticated host grants and revocation races on each
platform, and define whether adapter rejections should preserve known SDK errors
rather than conservatively report an unknown post-dispatch write.

## Reproduction and results

The matching-build verification is recorded in the follow-up evidence.
