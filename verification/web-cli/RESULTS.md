# W2 Web CLI verification and Windows handoff

Base: PR 217 merge `9b3e5fff0348b38e3424bd9877542be1e0bcbf1d`.
W0 candidate contract: `95caf0ad6f006af6800c8af7c4d6f33025e17d88`.
W1 implementation used for the SDK: `e177b58213f4a13fd523e1527ef10d97a5f80f1c`;
its evidence-only follow-up is `b7ac3de2e0ca3f3cd65f21253f876561eb857aad`.
The original W0/W1 candidate commits are not ancestors of the PR 217 base;
the baseline includes the W1 client via `5bee788e8`. W2 adds only its independent
consumer and verification files and needs a matching built SDK at runtime.

## macOS evidence

On macOS arm64, Node 22.14.0, Python 3.12.14, isolated headless Chrome
159.0.8154.113 and the W1 Release build SDK 2.8.0.0, Build 0, clean W1 revision:

- `node --test verification/web-cli/cli.test.mjs` passes simulated client tests
  for selection, one-use basis, permission denial, unknown write, partial result,
  no automatic replay, completion and batch stop.
- `AXIOM_W1_WEB_SDK=/tmp/axiom-w1-web-build/sdk/web node --test verification/web-cli/browser.test.mjs`
  drives the actual Playground UI through an isolated Chrome profile and
  localhost server. It verifies help, example, completion, history, two separate
  boards, permission denial, selection, read, incremental patch, atomic patch,
  import, preview, and actual JSON and PNG downloads. A real conflicting write
  is reported by W1 as `LIVE_WRITE_OUTCOME_UNKNOWN` and requires a new read.
  A real incremental batch commits one shape, fails a later text item with
  `REJECTED`/`unknown` and `remainingFrom: 2`, stops the command batch, and
  exposes the committed shape on explicit read. This is real Runtime behavior;
  it is not a network-disconnect test.
- The existing `verification/sdk_js/verify_browser.mjs` CPU Worker mode passed
  18 checks with this same SDK and WASM, including an actual module Worker,
  one job and one terminal result. It is a separate isolated SDK consumer test,
  not a claim that the Playground UI test itself drove an erase Worker job.
  Its JSON log is `/tmp/axiom-w2-worker-results.json` on the original machine.

Matching WASM SHA-256:
`a70c905d90009e646c1ed1cc2718aae1ada90e6196172edc7b01e4758ee723f3`.
Root JS SHA-256:
`277bc719e1685cf0263d6b9ce103e731b195e9aea889b8d99f84619a50625648`.
Browser profiles, downloads, staged server directories and processes are created
for the tests and cleaned up. The test server and Chrome debugging endpoint bind
only to loopback. A real lost transport response was not simulated here; the
unit client injects unknown outcomes. See W1's own evidence for its additional
real-write/lost-response injection.

## Windows independent-worktree retest

Apply the W2 patch or cherry-pick its W2 commit onto a **clean independent**
worktree at the stated PR 217 base. The accompanying handoff SDK is the same
Web build used above, not a Windows native ABI. Verify the two hashes above
after transfer, and keep its entire directory together. Install Node 22+, Python
3 and Chrome using the host's existing toolchain; do not change user settings.
From the worktree root in PowerShell, set the paths for this shell only:

```powershell
$env:AXIOM_W1_WEB_SDK = 'C:\path\to\handoff\sdk'
$env:AXIOM_W2_CHROME = 'C:\Program Files\Google\Chrome\Application\chrome.exe'
$env:PYTHON = 'python'
Get-FileHash "$env:AXIOM_W1_WEB_SDK\axiom.wasm" -Algorithm SHA256
Get-FileHash "$env:AXIOM_W1_WEB_SDK\axiom.mjs" -Algorithm SHA256
node --test verification/web-cli/cli.test.mjs
node --test verification/web-cli/browser.test.mjs
$env:AXIOM_EXPECTED_REVISION = 'e177b58213f4a13fd523e1527ef10d97a5f80f1c'
node verification/sdk_js/verify_browser.mjs "$env:AXIOM_W1_WEB_SDK" "$env:AXIOM_W2_CHROME" "$env:TEMP\axiom-w2-worker-results.json" cpu-worker
python demos/web-cli/serve.py --web-sdk "$env:AXIOM_W1_WEB_SDK"
```

For the interactive check, open the printed loopback URL, grant Board A read
and write, run the example, read and export, then switch to Board B and verify
independence and denial after removing a grant. Stop the server with Ctrl+C.
Record the actual revision, browser version, hashes, commands and results, and
any leftover process/temp directory if cleanup fails. The automated test closes
its own browser and asks the server to shut down; the manual server is separate.

Windows, physical pointer/IME, actual remote credentials, durable storage,
cloud acknowledgement, a genuine network loss and release packaging are not
verified by these results. The Web UI grants are local sample policy and do not
qualify a remote security boundary.

## Failure diagnostics

The browser test runs the same loopback playground through a verification-only
server wrapper. On failure it prints `AXIOM_WEB_CLI_DIAGNOSTICS` after cleanup:
bounded, timestamped request/response metadata, client failures, server and
browser lifecycle events, and dropped-event counts. Paths are restricted to
playground routes and exclude query strings; request and response bodies are
not recorded. The CDP listener is attached to the page target only, so requests
in worker targets may be absent. Server peer ports and paths help correlate
events, but are not a CDP connection ID mapping. A successful test retains its
normal concise output. A server `response` event records the handler's status
selection before transmission; it does not prove that the browser received it.

`node --test verification/web-cli/diagnostics.test.mjs` exercises bounded and
redacted recording, a synthetic missing SDK module and a synthetic early server
exit with an isolated real Chrome. The two browser fixtures require Chrome;
the process-exit fixture uses a POSIX executable. They assert that the default
browser test fails, the main Chrome and server processes exit, and their owned
temporary directory is removed; this does not enumerate Chrome helper PIDs.
These simulations do not reproduce or explain the observed natural connection
reset. The original browser assertions and their deadlines remain in effect.
