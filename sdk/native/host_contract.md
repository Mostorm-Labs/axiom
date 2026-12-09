# Native Host contract

A Host must provide the existing Runtime platform seam, not a parallel editor:

1. Create one `Session` and open a document with a full 128-bit ID.
2. On view attach, create independent canonical and transparent preview Skia
   providers and bind both through `RuntimePlatformAccess::core(owner)`.
3. Convert native events into `PlatformPointerBatch`; Runtime owns hit testing,
   AutoIntent, pressure, brush geometry, erase semantics and commit.
4. Service `RuntimeFrameOpportunity`; present provider work and echo the exact
   work/generation receipt through `finishFrameOpportunity` and
   `receivePlatformPresented`.
5. On resize/lost, cancel contacts and transition provider generations; on
   rebind, preserve document/History and reject stale commands.
6. On unmount, detach providers and input only. Close is an explicit Controller
   action after data custody and IME completion.

The provider performs surface/context/present/readback only. It does not own
semantic objects, selection, history, brush profiles or viewport intent.

The Windows native view binding keeps the HWND and logical viewport at the
host's DPI. When the canvas exceeds 1920×1080 pixels (1080×1920 in portrait),
the canonical and Skia preview buffers fit within that extent at the same
aspect ratio. DirectComposition scales both buffers to the attached HWND.
Input and Windows Ink use the host DPI, and `readState().surface` continues to
report the logical viewport size. The separate Windows annotation host uses
its own presentation policy.

On Windows, a host can opt in with `windowsRoundInk: true` in the native
session startup JSON. The attachment must provide a same-thread child HWND.
The native SDK routes its round-pen hardware and mouse input to the Windows
Ink host. Ordinary submitted pointer batches and the touch gesture path retain
their existing semantics. Input and camera or tool changes serialize on the
owner thread. A camera or tool change can return `BUSY` while a Windows stroke
is active. On release the SDK delivers one completed stroke to the existing
Runtime brush owner and retires the temporary stroke after qualified canonical
presentation. When requested, `version.features.windowsRoundInk` is `1` for an
initialized InkPresenter attachment and `0` for the Skia fallback. The HWND
ownership, ABI v1 layouts and attachment generation rules apply.
