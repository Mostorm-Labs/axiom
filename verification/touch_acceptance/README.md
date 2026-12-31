# Touch acceptance builds

These are isolated, development-only consumers. They use the matching Axiom
Runtime and SDK but are not installed into normal SDK or Demo packages. Build
with `AXIOM_TOUCH_ACCEPTANCE_DIAGNOSTICS=ON` to expose the private
`__touchAcceptance` Session command; the option defaults to OFF and has no
public SDK declaration. It reports Runtime contact identities, normalized
geometry, locked classification, current action and local writing/erasing
counts. Pending classification remains unknown. The host records raw platform
observations separately; when none arrives it reports unknown rather than
inventing a value.

The Electron host loads the assembled `web/` consumer through a loopback-only
HTTP server. Stage it from the matching installed Web SDK with
`python3 verification/touch_acceptance/stage_web.py --web-sdk <installed-js> --output <new-directory>`;
then place an Electron distribution in a separate adjacent directory and run
Electron with that output directory as its app argument. The staging script
adds input and private diagnostics hooks only to the copied acceptance wrapper.
The app writes `data/electron-events.jsonl` and `data/electron-snapshot.json`
under its own directory. `--smoke` uses a hidden window and programmatic setup. `--smoke-text` also
uses synthetic touch and composition events to exercise selected-object text,
the input carrier, undo/redo and subsequent pen input in Electron. Neither is
physical-touch or native IME evidence.

The Windows C++ host consumes a matching `AxiomNative` installation, including
its Windows binding. Configure `windows/` with `AXIOM_NATIVE_SDK_ROOT` and
`AXIOM_SOURCE_ROOT`, and deploy the matching `axiom.dll` and ICU assets beside
the executable. Its logs and snapshot are local to `data/`. The Win32
subclass observes only messages delivered to its own canvas and does not
register or steal input. Some InkPresenter input does not surface an OS contact
rectangle to that window; those raw values remain unknown. `--smoke` creates a
hidden canvas and tests programmatic setup, policy, undo/redo and snapshot
reopen; it does not prove display or physical touch.

Both applications start with the SDK defaults and seed committed ink and a shape.
The Electron sample also includes an ellipse and a Sticky with text for separated
finger selection, object movement and canvas navigation. Both applications
and support resetting the sample, policy controls, calibration, undo/redo,
saving/reopening, sample group and round. Logs are local acceptance evidence;
do not attach raw contact logs or device-specific deployment paths to a public PR.
