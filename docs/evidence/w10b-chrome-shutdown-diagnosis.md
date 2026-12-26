# W10B Chrome shutdown diagnosis, frozen candidate 0ac061870

Product candidate: clean `0ac061870dae8cadf5a372699e13a867a6c7bb25`;
Web archive SHA-256 `d81d0903af8c9444c010b9e198114eabc9baa81430a462fe3ee80bf4b1ac95a2`.
This follow-up changes only verification/release tooling and evidence, not the
candidate or its packages. The verification revision is the commit containing
this file, distinct from the product revision. Original 0ac platform evidence
and the earlier d37 batch remain in `w10b-0ac-candidate-validation.md` and
its linked external artifacts.

## Outstanding failure and scope

An earlier Chrome exit 2 from the d37 batch could not be traced to a retained
stderr dump. A later 0ac CPU-worker run under concurrent native builds retained
`Teardown watchdog expired; recording dump and terminating` and a wrapper's
`W10B_INJECTED child_status=2`: the wrapped Chrome really exited 2, even
though the wrapper itself also intentionally returned 2. See
`/Users/qing/orca/artifacts/axiom-w10b-0ac061870/chrome-injected-unconditional-baseline.json`.
This is distinct from the separately reproduced and fixed Runtime frame wait.
The Chrome failure is **not resolved** by the changes below. Chromium's
[macOS watchdog source](https://chromium.googlesource.com/chromium/src/+/HEAD/chrome/browser/shutdown_watchdog_mac.cc)
is useful context, not a symbolized stack or proof of the earlier root cause.

## Controlled observations

External evidence root: `/Users/qing/orca/artifacts/axiom-w10b-chrome-0ac`.
The local host is macOS 27.2.1 arm64, eight logical CPUs, 24 GiB RAM, Chrome
159.0.8154.113 and Node 24.19.0. Measurements with no *task* build running do
not claim exclusive ownership of the machine. For the load condition, two
fresh offline `build_native_sdk.py` builds, macOS arm64 and iOS simulator
arm64, each ran Ninja with `--parallel 6`; their separate logs and build dirs
are under the evidence root. Both finished successfully. They were workload,
not candidate packages, and started at the verification-only revision
`f3f5539012205e537425b4df0c32d62ce901fad1`.

An external copy of the f3 verifier and CPU-worker page adds timing, CDP target,
PID tree, pipe-event and sample recording, without removing assertions or
altering the installed 0ac SDK. It is diagnostic instrumentation, not a
byte-identical original verifier execution. Its saved `runner/` and
`instrument.py` make the instrumentation inspectable. During closure only
processes descended from the launched browser are sampled; `/usr/bin/sample`
at four seconds can perturb the measured process. Tree snapshots cannot prove
that a process never became reparented, but a subsequent check of all PIDs
seen in those snapshots found none remaining (`residual-record.txt`).

| Scenario | Runs | Browser.close to process exit, ms | Results |
| --- | --- | --- | --- |
| SDK CPU worker, no task build | 3 | 219, 143, 129 | all exit 0 |
| SDK CPU worker, two concurrent builds | 3 | 9100, 4104, 299 | all exit 0 |
| No SDK, blank Chrome page, no task build | 2 | 1407, 1270 | all exit 0 |
| No SDK, blank Chrome page, concurrent builds | 3 | 8790, 8611, 10330 | all exit 0 |

In the instrumented SDK runs, both Runtime close calls returned after their
worker terminate calls, and CDP showed no SDK worker target after the second
close. This does not prove every browser thread or helper is released. Chrome
closed the page socket before process exit; `exit` preceded stderr pipe `close`
by 87–769 ms in these samples. The first loaded SDK sample captured Chrome's
main thread during shutdown and then macOS CoreAnalytics exit handling; Chrome
was not symbolized, that run ultimately exited 0, and the no-SDK sample files
had no usable stack. These observations support investigating browser/system
shutdown under load, not attributing the watchdog to a particular component.
The no-SDK reproducer reproduces *slow close*, not the watchdog exit 2; neither
serialization nor any other isolation has been proven to prevent that failure.

Reproduction entry points are `minimal.mjs`, the diagnostic `runner/`, and the
`idle-*.trace`, `load-*.trace`, `minimal-*.trace`, `*.sample`, and build logs
under the evidence root. Example commands, from this worktree (use fresh output
names to preserve original records):

```sh
NODE="$PWD/.deps/emsdk/node/24.19.0_64bit/bin/node"
E=/Users/qing/orca/artifacts/axiom-w10b-chrome-0ac
SDK=/Users/qing/orca/artifacts/axiom-w10b-d37e788b/mcp-consumer-0ac/node_modules/@mostorm/axiom
CHROME='/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'
"$NODE" "$E/minimal.mjs" "$E/new-minimal.trace"
W10B_TRACE="$E/new-sdk.trace" AXIOM_EXPECTED_REVISION=0ac061870dae8cadf5a372699e13a867a6c7bb25 \
  "$NODE" "$E/runner/verification/sdk_js/verify_browser.mjs" "$SDK" "$CHROME" "$E/new-sdk.json" cpu-worker
python3 tools/release/build_native_sdk.py --target macos-arm64 --offline --macos-adhoc-sign --build "$E/new-mac-build" --output "$E/new-mac-install"
python3 tools/release/build_native_sdk.py --target ios-simulator-arm64 --offline --build "$E/new-ios-build" --output "$E/new-ios-install"
```

For the load comparison start both fresh builds concurrently and run the two
probes while both compilers are active; retain all outputs and real exit codes.
The build commands are non-publishing and consume the locked SDK dependencies.
The evidence copy's local symlinks to the demo/controller point into this
worktree, which must be retained until the evidence is transferred.

## Verification tooling change and regression

The existing verifier checked process `exit` before stderr had necessarily
closed and stored only a 32 KiB diagnostic tail. It now waits for process and
pipe closure within the existing 30-second deadline; a nonzero or signaled
exit, a deadline, or inability to flush the complete sidecar stderr file fails
the check. With a JSON output path, the full stderr is written alongside it as
`<output>.chrome-stderr.log`; the JSON tail remains for convenience. Automatic
regressions cover a diagnostic emitted *after* nonzero process exit, a normal
exit, a timeout, and full capture of 70,000 bytes despite the tail cap. The
sidecar test uses a POSIX fake browser and is skipped on Windows; Windows
behavior of this sidecar has not been independently exercised.

With these verification changes and the unchanged installed 0ac package:

- `node --test verification/sdk_js/pointer_input_test.mjs verification/sdk_js/chrome_shutdown_test.mjs`: 35 passed on macOS; `verification.tests.test_ci_trigger_boundaries`: 16 passed.
- Real Chrome CPU-worker: 18 checks, process exit 0; full Web browser suite: 71 checks plus frame handoff, process exit 0 (`final-cpu.json`, `final-full.json` and matching full stderr sidecars).
- A deliberate wrapper exit 2 caused verifier exit 1, retained `Chrome exit: 2/null`, and recorded `W10B_INJECTED child_status=0` (`final-injected.json` and sidecar). This is an injected test, not a real Chrome failure.

The verifier change prevents early loss of shutdown stderr; it does not fix the
prior watchdog. Any recurrence must fail, retain its sidecar and diagnostics,
and be investigated with a sample of the owned browser process at the actual
hang. Windows same-source package/consumer evidence, completion of required CI
and review, and a supported disposition of the real Chrome failure remain
acceptance blockers; keep PR 233 draft and do not merge or publish.
