# SDK diagnostic cache profiles v1

Cache profiles select the derived memory budgets of a Runtime instance. Pass
the option when creating an empty document or restoring a Snapshot. Omit the
option to use the platform policy. Native iPad sessions use the `high` limits
by default. This is session configuration.
Snapshot and Operation bytes retain their existing schema and identity.

| `diagnostics.cacheProfile` | Optional cache | Shared budget | Per-entry budget |
| --- | ---: | ---: | ---: |
| `low` | 32 MiB | 96 MiB | 8 MiB |
| `medium` | 128 MiB | 256 MiB | 32 MiB |
| `high` | 256 MiB | 512 MiB | 64 MiB |
| `unlimited` | Unbounded | Unbounded | Unbounded |

The limits apply to each of the canonical and preview renderers. Memory is
allocated on demand. Work, geometry, entry-count, GPU and platform allocation
limits continue to apply. The unrestricted profile can exhaust the device or
WASM heap. These budgets describe derived caches and their managed scratch
resources, so process memory also includes the document, fonts, images and
host allocations.

## Startup and readback

- Web uses `createRuntime` or `createController` with the optional
  `diagnostics: {cacheProfile: 'low'}` object. The Runtime's
  `diagnostics.readCacheProfile()` returns synchronously. Web Controller and
  React Native Controller reads return a Promise. On React Native the first
  effective read is available after the view attaches.
- The Windows DLL and native C bridge accept the same options in startup JSON.
  Request `{"command":"diagnostics","action":"readCacheProfile"}`. A successful
  response has `ok: true` and the profile record under `value`. The native
  owner-thread, reentrancy and buffer ownership rules apply.
- Read `readBuildInfo().features.diagnosticCacheProfiles === 1` on a live
  session to detect this capability. Use matching SDK declarations, host wrapper
  and engine. Invalid startup options are rejected during startup admission.
  Native calls made before attachment return `NOT_ATTACHED`. A Runtime unable
  to apply the requested profile rejects startup.

The returned record has `profile`, `supportedProfiles` and `limits`.
`profile` is `default` when the platform policy was selected implicitly.
`supportedProfiles` is the list of explicit values in the table.
`limits.optionalBytes`, `limits.sharedBytes` and `limits.entryBytes` are exact
byte counts for the applied policy, or `null` for an unbounded limit. The record
contains caller-owned values. Readback leaves selection, canonical content and
History untouched. It is available during edits and observes the same profile
across a surface rebind.

## Demo

The Demo owns the file container, resource resolution and board replacement.
Applying a profile opens a new Runtime from a diagnostic checkpoint. The new
owner uses the destination profile and restores content, resources and camera.
The local History starts again. The source profile in a diagnostic file is
informational. A failed restore leaves the previous board active.
