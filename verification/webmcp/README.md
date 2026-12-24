# W3 WebMCP verification and Windows handoff

Baseline: PR 217 merge `9b3e5fff0348b38e3424bd9877542be1e0bcbf1d`. W0 is contract `0.1.0`; W1 is the root Web SDK command client. The optional W3 code and tests are in `demos/webmcp` and `verification/webmcp`; W2 and SDK exports are untouched. See the adapter README for API sources, ownership and usage.

## Local evidence, 2026-12-24

macOS arm64, Node 22.14.0, Chrome 159.0.8154.113, isolated temporary Chrome profiles and ephemeral HTTP/CDP servers bound to `127.0.0.1`. All processes/profiles were cleaned up. The test used the existing W1 SDK 2.8.0.0 built from clean revision `e177b58213f4a13fd523e1527ef10d97a5f80f1c`; the baseline differs in Runtime test files and SDK README only, not SDK or Runtime implementation. JS SHA-256 `277bc719e1685cf0263d6b9ce103e731b195e9aea889b8d99f84619a50625648`, WASM SHA-256 `a70c905d90009e646c1ed1cc2718aae1ada90e6196172edc7b01e4758ee723f3`. Use a complete matching build, never a mixture of files. The previous W1 build evidence records locked prebuilt dependencies in `verification/web-commands/RESULTS.md`.

- Real Chrome with `--enable-features=WebMCP` registered seven capability-derived tools, enumerated and called them via the browser API, read/exported, patched, captured and decoded a 136×106 PNG, switched to an independent same-name board, denied an old tool and a revoked grant, and observed no tools after revoke. Real SDK conflict became W1's conservative `LIVE_WRITE_OUTCOME_UNKNOWN`. A real incremental write committed its first item and reported a failed/unknown second item. A subsequent attempt with the old basis was not dispatched and a new read observed the actual state.
- The lost response was fault-injected **after a real Runtime write**; the test checked one dispatch, `LIVE_WRITE_OUTCOME_UNKNOWN`, rejected reuse of its basis and read the committed position. This is not a network-disconnect test. The unflagged isolated Chrome had no `document.modelContext`; SDK creation and unsupported fallback succeeded.
- Existing real CPU Worker verification passed 18 checks with two Workers, one job and one terminal result using the same build. This is a separate real Worker regression, not a claim that WebMCP itself uses a Worker.
- Node simulated registry tests cover capability filtering, same-name routes, loss/no-replay, collision cleanup, a write held across revoke, and revoke during asynchronous registration. W1 W0-vector tests and generated contract consistency also pass. Simulated registry tests do not prove browser behavior.

Not verified: Windows, other browsers, a production origin trial, a browser extension or LLM agent, cross-origin frames, remote credentials, physical input, true process/network loss, durable persistence or release packaging. Browser WebMCP support and response serialization may change. The example is a host-owned opt-in module, not a published SDK feature.

## Reproduce on macOS or Linux

Use Node 22+, a Chrome executable supporting the experimental API, and an absolute path to an existing complete matching W1 Web/WASM SDK. Tests start no interactive demo server and touch no browser profile or global settings.

```sh
node --test verification/webmcp/adapter.test.mjs verification/web-commands/contract.test.mjs
python3 tools/command-contract/generate.py --check
AXIOM_W3_WEB_SDK=/absolute/path/to/sdk/web AXIOM_W3_CHROME=/absolute/path/to/chrome \
  node --test --test-force-exit verification/webmcp/browser.test.mjs
AXIOM_W3_WEB_SDK=/absolute/path/to/sdk/web AXIOM_W3_CHROME=/absolute/path/to/chrome AXIOM_W3_FLAGS=none \
  node --test --test-force-exit verification/webmcp/browser.test.mjs
```

The flagged run requires actual API support and fails if it is absent; the unflagged run records whether it is available and verifies the fallback when absent. For a matching SDK built at revision `$SDK_REV`, run the independent real Worker regression with:

```sh
AXIOM_EXPECTED_REVISION="$SDK_REV" node verification/sdk_js/verify_browser.mjs \
  /absolute/path/to/sdk/web /absolute/path/to/chrome /tmp/axiom-w3-worker.json cpu-worker
```

## Windows independent-worktree retest

Apply the W3 commit or `git apply` the accompanying `git format-patch` in a **separate worktree based on the baseline above**. Supply an intact SDK directory containing matching JS, WASM, resources and Worker files; inspect its build identity rather than mixing artifacts. The patch contains no SDK binaries. In PowerShell, set the paths to the local artifacts and executable:

```powershell
$env:AXIOM_W3_WEB_SDK = 'C:\absolute\path\to\sdk\web'
$env:AXIOM_W3_CHROME = 'C:\Program Files\Google\Chrome\Application\chrome.exe'
node --test verification/webmcp/adapter.test.mjs verification/web-commands/contract.test.mjs
python tools/command-contract/generate.py --check
node --test --test-force-exit verification/webmcp/browser.test.mjs
$env:AXIOM_W3_FLAGS = 'none'
node --test --test-force-exit verification/webmcp/browser.test.mjs
Remove-Item Env:AXIOM_W3_FLAGS
$env:AXIOM_EXPECTED_REVISION = '<revision reported by this SDK build>'
node verification/sdk_js/verify_browser.mjs $env:AXIOM_W3_WEB_SDK $env:AXIOM_W3_CHROME "$env:TEMP\axiom-w3-worker.json" cpu-worker
```

Record the actual SDK revision/version/hashes, Chrome version, flag, results, failures and Worker output; report unsupported API separately from a passing real registration test. Ask the coordinator to dispatch `windows-dev` for this independent retest. No Windows result is claimed here.
