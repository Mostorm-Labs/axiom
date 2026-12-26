# W10B Web fence diagnosis

This follow-up does not replace the original `d37e788b5e295dbdcee4c014678eef58569a2b7c`
candidate evidence in [w10b-candidate-validation.md](w10b-candidate-validation.md).
The implementation and verification changes in this commit change the source
identity. The original candidate packages and the Windows evidence for that
revision must not be represented as packages built from this revision.

The initial Demo timeout left a pending create intent in phase `ready` with no
active contact and no canonical object. A controlled browser experiment using
the original SDK bytes held a real, already-signaled canonical WebGL fence,
created another object and waited 1.5 seconds. After 91 held polls the new
intent was still ready and canonical generation remained unchanged; releasing
that same fence allowed it to commit. See the local retained
`diagnosis/fence-probe.json` and `diagnosis/pending-fence-before.json` under
`/Users/qing/orca/artifacts/axiom-w10b-d37e788b`.

The Web adapter polled an outstanding fence without entering another Runtime
owner opportunity; the existing pending-intent service ran only when preparing
a frame. The fix calls the existing owner pump for sealed pending intents while
the fence remains outstanding. It does not prepare another frame or qualify a
presentation receipt. It is private to the Web adapter and adds no public API.
An initial broader experiment also serviced active reserved contacts and failed
the existing preview-fence test; the final change limits the condition to
sealed pending intents. The new `pending-fence` browser test requires the
canonical operation to commit while the real fence remains held, checks that
the new generation was not falsely presented, then releases the fence and
requires presentation. Before the fix this test timed out with a ready create;
the final local build passed it, the existing `frames` regression and the real
CPU worker test. The original failed and passing JSON logs are retained in the
same diagnosis directory, as are the 31 pointer-input tests and the source test
results summarized by the worker handoff.

The first CPU worker browser test itself returned PASS but the Chrome process
subsequently exited 2. Its pre-shutdown observation is preserved in
`diagnosis/chrome-original-observation.json` and the nonzero exit in
`web-build.log`; an earlier second build reused the evidence path, so the
original detailed shutdown observation was overwritten. Four subsequent
CPU-worker probes under concurrent Web compilation and four without that
compilation all passed and exited 0. Those samples do not establish the cause
of the original exit or exclude a recurrence. The verifier now records Chrome
diagnostics at shutdown as well as startup, and retains the existing strict
nonzero-exit failure. Chromium's current
[result-code definitions](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/content/public/common/result_codes.h)
include a hung-process code of 2, but that mapping alone does not prove the
cause of this particular browser exit. Do not treat this observation as a
resolved Chrome root cause.

For a reproducible package-level regression, build a clean Web candidate with
`tools/release/build_preview.py` as described in the original evidence. The
normal package verification invokes `verify_browser.mjs` in `pending-fence`
mode against the installed npm package. The rest of the existing browser,
Demo and CPU worker checks remain required; there is no retry or relaxed
acceptance in this change.
