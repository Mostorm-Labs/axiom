# W14 local installation and offline browser run

The tested integration commit on 2026-12-27 was
`5d67a32bc89fa71ee4ce5968dd56820b1f058e07`, tree
`e05c37ac877b0af02baba4d6631e6e4df30c0cc6`. This record was written after
the run. The version is 2.11.0.0 with MCP 0.7.1. All packages are local Build 0,
`NOT_QUALIFIED`. Nothing was published. The default entry points are unchanged.
The companion [run data](MBP1573-RUN.json) contains hashes from this machine.

## Clean installs

The host was arm64 macOS 15.7.3, AppleClang 17, Python 3.12.10, Node 24.18.0,
CMake 4.0.1 and Ninja 1.11.1. For each revision the expected Git ID came from
the intake or the read-only remote tip. The source tree and clean status were
checked before building. Local extracts of both locked r1-full-v1 Release Skia
archives passed archive and installed checks. The Semantic v2 Store was cloned
privately, with offline target resolution via `tools/setup_build_environment.py`
for `macos-arm64` and `web-wasm32`. The CMake launcher translated explicit
`--parallel 6` to `--parallel 1`. The compilers used the locked JSON,
googletest and xxHash revisions. The application used the installed public
entry points. No Runtime, SDK or dependency source was patched.

* Used `tools/release/build_native_sdk.py --target macos-arm64 --offline
  --macos-adhoc-sign` with new build and output directories. Verified installed
  hashes, signature, full SDK version, revision and clean Runtime readback.
* Used `verification/w5-headless/build_web.py` with Web facts, Emscripten 6.0.6,
  bundled Node 24.19.0 and WebGL2 Skia. Ran CMake install, the consumer package
  builder and npm package preparation locally. Verified the complete JS payload,
  feature closure and each of 48 installed files against the manifest.
* Built MCP with the same-source W13 TypeScript staging helper, used
  `mcp_package.pack` and `headless_package.py`, then the W14 consumer-lock helper.
  Each consumer ran `npm ci --offline --ignore-scripts --no-audit --no-fund`.
  Compared 96 runtime dependencies by version, URL and integrity with the
  original lock and checked the installed MCP dist against the tested dist.
  The installed host verifier checked 84 files. The two-process
  `installed.mjs` check passed under source denial, including managed save,
  no-replace, sentinel preservation and reopen. The separate Native Gateway
  test passed committed-response loss and regrant fencing. Its staged driver
  retained the test directory instead of deleting it in the cleanup clause.
* Built the Release CLI against that install. The macOS package verifier
  checked both strict signatures after extraction, denied network and arbitrary
  execution and rendered a 320×180 PNG with 325 distinct colors. The official
  MCP client found nine tools and passed draft, Chinese path/text, preview,
  no-overwrite and source preservation checks. CTest passed 23/23 with a short private TMPDIR.

## Browser trust and controls

The installed macOS Chrome 159.0.8154.113 failed strict validation on framework
FinderInfo. A separately mounted, read-only Google stable DMG failed strict
validation on app_mode_loader. Chrome for Testing mac-arm64 159.0.8154.112
carried an ad hoc signature and failed strict verification. The official
[enterprise package](https://dl.google.com/chrome/mac/universal/stable/gcem/GoogleChrome.pkg)
passed installer signature and notarization. Private expansion without installing
produced Chrome 159.0.8154.113 with `com.google.Chrome`, team `EQHXZ8M8AV`,
strict deep signature verification and accepted Gatekeeper assessment. No
macOS Chrome was launched. No application was repaired or security property
removed. The controlled macOS source, user-write and network checks passed,
but nested Seatbelt initialization exited 71 with Operation not permitted.

At VM selection there were 46 GiB free and 16 GiB RAM. Apple Virtualization
reported a 4 GiB memory minimum and returned a 16,814,137,790-byte macOS
restore image. Reserving a 32 GiB guest disk plus working space would exceed
that budget. The test used an ephemeral Linux arm64 guest under Apple's
[Virtualization framework](https://developer.apple.com/documentation/virtualization/running-linux-in-a-virtual-machine)
with two virtual CPUs and 4 GiB RAM. The guest booted from a private kernel
and RAM filesystem. It had no network adapter, block device, socket device,
host directory, clipboard or host input channel. Its only serial channel
provided output. The guest checked that only loopback was present.

The actual browser was Google Chrome Stable **Linux arm64 159.0.8154.112**,
one patch below the verified macOS application. GPG verification of the
[Google index](https://dl.google.com/linux/chrome/deb/dists/stable/InRelease)
used the [Google signing key](https://www.google.com/linuxrepositories/).
The package SHA-256 matched the signed package list. The Debian 13 package
index passed signature verification with the [Debian archive keys](https://ftp-master.debian.org/keys.html).
Package bytes were checked against the indexed SHA-256 values. Linux Node
24.18.0 was checked against the official Node SHASUMS. Guest Python was 3.13.5.

Each new boot ran as guest UID 1000 for the browser and drivers, with a
private HOME, short TMPDIR and new profiles. Preflight created a real DOM
canvas, obtained WebGL2 via ANGLE SwiftShader and checked Chrome's sandbox
status page for namespace and Seccomp-BPF protection. Renderers reported
Seccomp mode 2. The broker and GPU reported mode 0. The controls used Chrome's
native sandbox settings and did not require identical seccomp modes across
roles. No physical GPU or input result is claimed.

## Standard browser and checkpoint tests

The standard test image included the minimal matching driver layout and
installed packages. It is separate from the source-denied AXMB test.

* `verify_browser.mjs` in controller mode passed 17 checks with the packaged
  Demo, expected full revision and clean readback. Demo and installed SDK WASM
  and facade bytes matched. The W1 commands, grouped transforms, cancellation,
  W16 Web Gateway and Web CLI browser tests passed 5/5 with zero skips.
  The three additional build reports matched the expected revision and clean
  state. The Gateway checked one commit after loss of its response.
* The W5 browser test was split at its existing checkpoint boundaries because
  Linux cannot load the macOS framework. A sandboxed macOS owner issued the
  grant. A Linux browser with its guest-local Gateway imported the font and
  shape, observed one committed write and the expected unknown-outcome error,
  fenced the old controller and closed. A checked serial export carried the
  full checkpoint to macOS. The installed owner took custody, checked the
  prior target and permissions, changed translation from 40 to 70, rendered,
  restarted and handed back revision 2. A new guest verified the restored
  scene, resource bytes and stale basis rejection. Both Web opens checked the
  exact revision and dirty flag. The Gateways used separate loopback endpoints.
  This establishes staged checkpoint interoperability. The unmodified single-host
  W5 browser test and continuous cross-OS connections remain untested.

## Source-denied AXMB save and reopen

This used a separate VM image and separate Native consumer. The guest input
was limited to the verified Web SDK, two installed host codecs, the small test
driver and controls, plus the new synthetic AXMB. There was no source checkout,
real user directory, shared host filesystem or credential input. Guest
isolation follows from absent devices and absent files for the **entire** guest,
including processes created after the point-in-time inventory. Before the edit
the driver checked missing source and synthetic outside-user paths for read
and write access, the read-only test tree, SDK reads, private writes, loopback,
DOM/WebGL2, browser and renderer presence and sandbox flags. It recorded the
driver, Chrome, Crashpad, zygotes, GPU, utilities and renderers. These are
VM-wide controls plus a process inventory, not per-helper file-open calls.

On macOS the dedicated consumer denied file data and writes under the real
user root except its private install and test subtree. It denied incoming and
outgoing network access. A sacrificial child checked actual opens. Before the
Web edit a Native calibration opened the installed Runtime. At reopen the
verifier paused the actual consumer and repeated `sandbox_check` on the
verified Node PID and its Python child loading the framework. Both denied
source and outside-sentinel reads, outside-sentinel writes and generic outbound
network access. Both allowed installed-manifest reads and private output writes.
The controls used task-owned sentinels only. The macOS nested-sandbox failure
remains recorded separately. No browser ran within that failed profile.

The original probe opened the project but received `INVALID_ARGUMENT` from
`createShape`. Its fixed object ID lacked the matching generation.
`CanvasRuntimeFacade::createProgrammaticShape` rejects that pair before calling
the editing owner. Chrome stopped, no PNG or project was written and the input
matched its producer. The correction passes `before.generation` unchanged from
`readState()`. It changes only the probe.

A second producer used an empty store and a fresh proof. Its hash differed
from the rejected input. In a new VM, the split version of
`independent-browser.mjs` added one shape (4 → 5), retained prior objects,
compared PNGs, saved once, closed Chrome with exit 0 and checked the AXMB
container. The host received only the synthetic output, PNG and result over
the output console with length and SHA-256 checks. After guest shutdown the
installed Native consumer checked both Runtime identities, input preservation,
document identity, both shapes, object transforms and all three resource
payloads. The browser output was 16,630,433 bytes. This test used a driver
split at the existing post-close readback, with Linux Chrome selected explicitly.
The original macOS single-process launch path remains untested.

## Historical scope

The historical source copies used independent Git metadata and exact
revisions. Each had a fresh native build, local host tarball, runtime lock and
install. The old 2.10.0.0 W5 host used the reviewed POSIX repacker with local
label 0.0.0. Its older Skia fetcher rejected the newer offline switch at
preflight. The installed SDK passed the original verifier and returned
`source=installed`, zero downloaded bytes, with a non-network fallback URL.
No older package was treated as a published archive.

For Scene drafts, separate old → 099372 → old and old → 125260 → old
`ts-version-drill.mjs` runs used each checkout's own MCP dist and source-profile
Scene facade, built and packed separately. Each had its own copy of
`tools/axiom-cli/examples/scene.json`, byte-identical across these checkouts.
Both passed independent offline installation, readback and preservation checks.
Those historical facades contain no Web engine.

The resource-bearing old → 099372 → old, old → 125260 → old and
old → 5d67 → old runs each passed with object counts 2 → 3 → 4 → 5 and
managed versions 7 → 10 → 13. In each case the independent C client edited
the new-side copy, rejected duplicate publication and passed W5 reopen.
The second 5d67 producer used for the Web save has its own receipt.

Each AXMB run followed [the POSIX sequence](POSIX-REPRODUCIBILITY.md) with a new
producer, its own W6 fixture, fresh input proof, separately linked C ABI driver,
independent edit and installed W5 reopen. The original 099372 probes were
unchanged. For 125260 and 5d67 the only generated difference in each of the
two revision-bound probes was the expected full revision. Each run used
the matching installed consumer and SDK. The host was restricted to loopback
outbound connectivity and the independent client denied networking. The
unmodified Windows old host still imports `fcntl` and uses POSIX file APIs.
[Historical Windows evidence](WINDOWS-FINAL.md) separates its failure from
the adapted host. No Windows machine was assigned here. Linux ran the browser
only. The release builder has no accepted Linux Native target. No existing
product UI was supplied. The playground, controllers and independent clients
do not establish such interoperability, physical input or power-loss durability.

## Local execution details

The following are the main host commands. Paths stand for private directories
from this run. The serial CMake launcher described above was on PATH. The
browser commands below ran separately inside the offline guest.

```sh
python3 tools/setup_build_environment.py --semantic --target web-wasm32 \
  --offline --status --facts-output "$R/web.json"
python3 tools/release/build_native_sdk.py --target macos-arm64 --offline \
  --macos-adhoc-sign --skia-install-root "$R/skia" --build "$R/build" --output "$R/native"
python3 verification/w5-headless/build_web.py --facts "$R/web.json" --emsdk "$EMSDK" \
  --skia "$R/skia/web-wasm-webgl2/release" --build "$R/webbuilddir"
cmake --install "$R/webbuilddir" --prefix "$R/web-install"
python3 verification/w13-native-mcp/prepare-typescript.py --output "$R/ts"
python3 tools/release/headless_package.py --dependencies "$R/ts/mcp/node_modules" --output "$R/stage"
cmake -S tools/axiom-cli -B "$R/cli" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DAXIOM_JSON_INCLUDE_DIR="$PWD/.deps/nlohmann-json/single_include" -DAXIOM_NATIVE_SDK="$R/native"
cmake --build "$R/cli" --parallel 1
ctest --test-dir "$R/cli" -j 1 --stop-on-failure --output-on-failure
```

The VM launcher and split drivers were local verification aids. Their hashes
identify the run. They are not installed SDK features. The standard driver
included the repository's test harnesses, the extracted Demo, installed
`@mostorm/axiom`, verified host dist, matching Live agent and locked Node
dependencies. With the private guest paths and Chrome variables documented
in the handoff, this run used the following commands.

```sh
node verification/sdk_js/verify_browser.mjs /test/demo "$CHROME" /work/result.json controller
node --test --test-reporter=tap --test-concurrency=1 \
  verification/web-commands/browser.test.mjs \
  verification/w16-batch/group-browser.test.mjs \
  verification/w16-batch/cancel-browser.test.mjs \
  packages/axiom-mcp/test/w16-gateway-browser.test.mjs \
  verification/web-cli/browser.test.mjs
```

For W5, split `headless-browser.test.mjs` after the first browser shutdown
and at `giveToBrowser`. The guest used `startLoopbackGateway` with the test
board, fresh credentials and the guest origin. The Native service held the
original browser grant until receipt of the closed checkpoint. It continued
through the original Native assertions. Transfer only the grant revision,
checkpoint, synthetic comparison values and stale target/basis between phases.
For AXMB, split `independent-browser.mjs` after Chrome exits and the container
checks complete. Send the edited bytes, PNG, result and checksums for readback
against the preserved input. Keep the no-overwrite outputs and use new
synthetic stores per run. Neither split requires host networking in the guest.
