# SDK diagnostic cache profiles v1

Cache profiles select the derived memory budgets of a Runtime instance. Pass
the option when creating an empty document or restoring a Snapshot. Omit the
option for the common Web and native SDK defaults. Each renderer has a
512 MiB optional cache within a 1536 MiB shared budget and a 64 MiB entry
limit. At 1024 MiB, owner service can reclaim unused derived data. The default
session allows 32 pending local intents, 32 ordered display contributions and
48 concurrent work grants of up to 80 MiB each. These allocations share the
managed budget. The 2 GiB main WebAssembly memory ceiling applies only to Web.
The policy is independent of device type, RAM hints, display size and zoom.
Explicit diagnostic profiles retain their own limits.
Snapshot and Operation bytes retain their existing schema and identity.

| `diagnostics.cacheProfile` | Optional cache | Shared budget | Per-entry budget |
| --- | ---: | ---: | ---: |
| `low` | 32 MiB | 96 MiB | 8 MiB |
| `medium` | 128 MiB | 256 MiB | 32 MiB |
| `high` | 256 MiB | 512 MiB | 64 MiB |
| `higher` | 384 MiB | 768 MiB | 96 MiB |
| `extreme` | 512 MiB | 1,024 MiB | 128 MiB |
| `maximum` | 768 MiB | 1,536 MiB | 192 MiB |
| `ultra` | 1,024 MiB | 2,048 MiB | 256 MiB |
| `unlimited` | Unbounded | Unbounded | Unbounded |

The limits apply to each of the canonical and preview renderers. Memory is
allocated on demand. Work, geometry, entry-count, GPU and platform allocation
limits continue to apply. The unrestricted profile can exhaust the device or
WASM heap. These budgets describe derived caches and their managed scratch
resources, so process memory also includes the document, fonts, images and
host allocations.

Metal's retained overview uses up to 512 Ki pixels through `high`. The four
larger tiers allow up to 768 Ki, 1 Mi, 1.5 Mi and 2 Mi pixels, respectively.
`unlimited` also uses the 2 Mi pixel ceiling. Available budget, the viewport,
and the board determine the actual resolution. The renderer can retry with
the baseline pixel allowance if the larger overview or its erase layers fail
admission.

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
`profile` is `default` when no diagnostic profile was supplied. Use the numeric
limits to distinguish the standard SDK from builds with explicit budgets.
`supportedProfiles` is the list of explicit values in the table.
`limits.optionalBytes`, `limits.sharedBytes` and `limits.entryBytes` are exact
byte counts for the applied policy, or `null` for an unbounded limit. The record
contains caller-owned values. Readback leaves selection, canonical content and
History untouched. It is available during edits and observes the same profile
across a surface rebind.

`readBuildInfo().features.diagnosticCacheUsage === 1` indicates support for
`diagnostics.readCacheUsage()`. The native request is
`{"command":"diagnostics","action":"readCacheUsage"}` with no binary payload.
The successful `value` contains `canonicalBytes` and `previewBytes` as exact
decimal strings. They sample the bytes currently charged to the two renderer
budgets and include managed scratch and pending GPU releases. Each counter is
sampled independently. Overall process and GPU memory include other allocations.
The SDK reads the counters on the established owner thread without scheduling
render work or waiting for the GPU. Web Runtime reads return synchronously.
Controller reads return a Promise. Session attachment and buffer lifetime rules
are the same as for `readCacheProfile()`.

## Demo

The Demo owns the file container, resource resolution and board replacement.
Applying a profile opens a new Runtime from a diagnostic checkpoint. The new
owner uses the destination profile and restores content, resources and camera.
The local History starts again. The source profile in a diagnostic file is
informational. A failed restore leaves the previous board active.
The diagnostics panel displays charged renderer bytes in MiB and samples about
once per second while the panel is open.
