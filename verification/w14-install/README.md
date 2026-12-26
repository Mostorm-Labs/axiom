# W14 local installation verification

`installed.mjs` runs the installed, explicitly selected W5 host and installed
official MCP client from a private npm consumer. It takes the consumer root,
matching Native SDK root, and a new output directory. It uses a private HOME,
creates and checkpoints a new Runtime document, imports it into the W5 managed
store, discovers Gateway tools, creates a shape through MCP, compares PNG
before and after the edit, saves the managed version, and publishes an AXMB
`.axiom` file. A second host and Runtime process opens that file, edits and
exports another file. The first file and a sentinel are compared afterwards;
duplicate output is rejected. This test is not an independent product or SDK
application, nor an upgrade or rollback test.

The candidate host is staged from a clean source checkout with:

```sh
python3 tools/release/headless_package.py --dependencies /absolute/isolated/node_modules \
  --output /absolute/new-stage
npm pack /absolute/new-stage --ignore-scripts --pack-destination /absolute/package-output
```

The isolated dependencies must have the exact direct MCP and TypeScript
versions in the source package plus the matching SDK facade. The packer builds
the MCP distribution from the current source in a private temporary directory,
copies the W5 host and necessary JS modules, and records the source, dirty state,
version and every staged file hash. `--allow-dirty` is for investigative local
tests only; the package verifier rejects such a candidate. npm must still
resolve the host's declared dependencies. The tarball, matching Native SDK and
CLI must be separately verified and installed from trusted candidate artifacts;
the bundled source-profile Web modules contain no WASM.

For a reproducible local install, place the verified tarballs in a `packs`
directory and create a new sibling consumer from the **matching source** MCP
lock. `make-consumer-lock.py` preserves the locked runtime dependency versions,
registry URLs and integrity values, checks the local package identities, and
pins each supplied tarball by its SHA-512. It does not replace verification of
the tarball SHA-256, code signatures or SDK file manifests.

```sh
python3 verification/w14-install/make-consumer-lock.py \
  --lock "$SOURCE/packages/axiom-mcp/package-lock.json" --revision "$REVISION" \
  --output "$ROOT/host-consumer" --tarball "$ROOT/packs/$HOST_TARBALL"
python3 verification/w14-install/make-consumer-lock.py \
  --lock "$SOURCE/packages/axiom-mcp/package-lock.json" --revision "$REVISION" \
  --output "$ROOT/ts-consumer" --tarball "$ROOT/packs/$SDK_TARBALL" \
  --tarball "$ROOT/packs/$MCP_TARBALL"
npm ci --prefix "$ROOT/host-consumer" --ignore-scripts --no-audit --no-fund
npm ci --prefix "$ROOT/ts-consumer" --ignore-scripts --no-audit --no-fund
```

After the accepted packages are cached, repeat `npm ci --offline` in a fresh
consumer containing the same package and lock files. Use a task-local npm
cache and HOME; no publication is needed. The helper accepts local Build 0
candidates. The source MCP tarball's version and dependency range are checked,
but its source revision must be established by separately comparing the tested
distribution and the source build; its npm metadata has no revision field.

After installing the local host tarball into an isolated consumer and verifying
the tarball checksum, package inventory, SDK identity and CLI package, run:

```sh
python3 "$CONSUMER/node_modules/@mostorm/axiom-headless-local/bin/verify.py" \
  "$CONSUMER/node_modules/@mostorm/axiom-headless-local" \
  --revision "$REVISION" --sdk-version "$SDK_VERSION"
node verification/w14-install/installed.mjs "$CONSUMER" "$NATIVE_SDK" "$NEW_OUTPUT"
```

The expected revision, version and artifact digests must come from a trusted
handoff, not only the package under test. The manifest is integrity metadata,
not a signature. `tools/release/headless-local.md` describes the operator and
unknown-outcome boundaries. Do not point the test at a real user store.

For a macOS source-denial check, copy this driver into the disposable consumer,
and use an OS sandbox that denies repository file-data reads except its isolated
candidate/output directory. Verify the denial against a known repository file
and the exception against the installed manifest before running. The process
still needs loopback networking and its installed Python and Node executables.
Do not mistake the TS Scene `.axiom.json` interchange file for an AXMB project.

Complete platform acceptance also requires a same-source installed CLI and
matching npm packages, a genuinely independent SDK application or actual
product editing the same project, old-to-new-to-old installed artifacts,
compatibility and recovery checks, and the latest integration merge. Windows
requires a Windows implementation of the W5 POSIX host and real-host tests;
Linux requires its missing accepted Native/Skia target and real-host tests.
Neither is established by the macOS driver.

`upgrade-rollback.mjs` runs three **sequential** processes against one private
W5 managed store: old, new, old. It checks a fresh target and basis each time,
identity and saved-version continuity, edits and saves at each version, source
and prior-output preservation, and a sentinel. The old W5 host used here was
repacked from the old source using W14's packaging mechanism; its local npm
version `0.0.0` is a test label, not a historical published version.
`ts-version-drill.mjs` separately tests the installed 0.6.0/0.7.0/0.6.0 TS
Scene drafts and does not execute Web WASM or edit an AXMB document. The small
fixture generator uses the installed old SDK and app-owned AXMB adapter.

`independent-browser.mjs` is a separate installed Web SDK consumer and is not
the W6 paired test host or a product UI. Neither source-denied attempt passed.
The second attempt's Chrome subprocesses failed sandbox initialization before
the application loaded; see RESULTS. Do not rerun the same setup as if it were
a fix or count this script as a passing result. The following describes the
retained diagnostic: it uses repository-locked installed packages, denies
source reads, and denies writes elsewhere in the user home:

```sh
REPO="$(pwd -P)"
CANDIDATE="$REPO/out/w14-candidate"
USER_ROOT=/Users/qing
test ! -e "$CANDIDATE/browser-diagnostic.mjs" && cp verification/w14-install/independent-browser.mjs "$CANDIDATE/browser-diagnostic.mjs"
PROFILE="(version 1)(allow default)(deny file-read-data (subpath \"$REPO\"))(allow file-read-data (subpath \"$CANDIDATE\"))(deny file-write* (subpath \"$USER_ROOT\"))(allow file-write* (subpath \"$CANDIDATE\"))"
# Confirm that a known repository file is denied and the installed manifest is readable.
/usr/bin/sandbox-exec -p "$PROFILE" /bin/cat "$REPO/CMakeLists.txt" >/dev/null  # must fail
/usr/bin/sandbox-exec -p "$PROFILE" /bin/cat "$CANDIDATE/native-sdk/native-manifest.json" >/dev/null  # must succeed
HOME="$CANDIDATE/home" TMPDIR="$CANDIDATE/tmp" /usr/bin/sandbox-exec -p "$PROFILE" \
  node "$CANDIDATE/browser-diagnostic.mjs" \
  "$CANDIDATE/generated-ts/node_modules/@mostorm/axiom" \
  "$CANDIDATE/generated-host" "$CANDIDATE/native-sdk" \
  "$CANDIDATE/upgrade-rollback-run/projects/new.axiom" \
  "$CANDIDATE/independent-web-new-diagnostic" 099372fee96a421a025acc50fbe95712770a3edb
```

The Chrome profile and HOME are created below the new output directory. The
known `.axiom` input is synthetic and was closed before this run; its SHA-256
is `3231dec166d958b6e2f9fc4f99073b1ac5a15aca67a17595e0a22cad36b7b940`.
Verify its digest before any further attempt; a changed file or existing output
requires inspection, not automatic replay. This headless test needs an exclusive
browser window and does not start or share an interactive demo.

`isolation-probe.py` calibrates source, candidate, temporary write and network
checks on a controlled macOS child. It uses private `sandbox_check` SPI and
is not a browser or a complete security assessment. For this task's retained
candidate, run from the worktree root:

```sh
python3 verification/w14-install/isolation-probe.py \
  --source "$PWD/CMakeLists.txt" \
  --candidate "$PWD/out/w14-candidate/native-sdk/native-manifest.json" \
  --user-root /Users/qing --candidate-root "$PWD/out/w14-candidate"
```

The optional process inspection checks an exact executable and two policy
queries only; it does not validate a process tree or establish network
isolation. See RESULTS for the prerequisites and remaining independent-client
gap. Do not launch WebKit in the real user's account as a substitute for an
isolated GUI environment.
