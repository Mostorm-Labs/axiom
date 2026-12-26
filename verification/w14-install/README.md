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

For the historical old-source repack, use a separate clean checkout at
`e9c8bfa4af681ff7f34978ee4f5573715bd18e85` and the matching 2.10.0.0 SDK.
`repack-old.py` derives its ephemeral adapter from the checked-in W14 packer,
checks the old checkout's exact revision and cleanliness, uses the old source
for the host and MCP build, and uses the current checked-in package verifier.
It writes a local `0.0.0` host label; it does not recreate a historical
published artifact or promise a byte-identical npm archive. After verifying the
old SDK and collecting matching isolated build dependencies, run:

```sh
python3 verification/w14-install/repack-old.py --old-source "$OLD_SOURCE" \
  --dependencies "$OLD_BUILD_NODE_MODULES" --output "$NEW_OLD_HOST_STAGE"
npm pack "$NEW_OLD_HOST_STAGE" --ignore-scripts --pack-destination "$PACKS"
```

The old build dependency preparation used the W13 source-profile helper with
only its source root changed to the old checkout. Its exact adapter can be
reconstructed in a private, disposable `$WORK` directory as follows; no old
checkout file is modified. Use the package cache and npm configuration only
for this task, and use `--offline` after the required tarballs are cached.

```sh
python3 - "$PWD/verification/w13-native-mcp/prepare-typescript.py" "$WORK/prepare-old.py" <<'PY'
from pathlib import Path
import hashlib, sys
path = Path(sys.argv[1])
if hashlib.sha256(path.read_bytes()).hexdigest() != '71f1eeb4fc12fc9fc0c8e04efd5149333b3df4d49b02eb92f70b15bca3539137':
    raise SystemExit('W13 helper changed; inspect before reproducing')
source = path.read_text()
old = 'ROOT = Path(__file__).resolve().parents[2]'
new = 'ROOT = Path(os.environ["AXIOM_W14_OLD_ROOT"]).resolve()'
if source.count(old) != 1:
    raise SystemExit('W13 helper changed; inspect before reproducing')
Path(sys.argv[2]).write_text(source.replace(old, new, 1))
PY
AXIOM_W14_OLD_ROOT="$OLD_SOURCE" python3 "$WORK/prepare-old.py" --output "$NEW_BUILD_DEPS" --offline
OLD_BUILD_NODE_MODULES="$NEW_BUILD_DEPS/mcp/node_modules"
```

This helper resolves a source-profile SDK facade and development tools, not a
complete Web/WASM SDK. Its initial npm lock resolution can differ in
transitive versions from the repository lock; do not cite it as the locked
consumer installation. For the actual old and new installed consumers, use
`make-consumer-lock.py` above with each matching revision's original lock and
verified local tarballs, then `npm ci --offline` in fresh consumers and compare
all runtime versions, resolved URLs and integrities against that source lock.
The npm cache is task-local and must already contain the exact lock entries;
missing entries are an offline failure, not permission to change dependencies.

`native-file-client.mjs` exercises the official-client Scene draft file and PNG
check, including Chinese paths, an unchanged source and rejected overwrite.
It takes explicit canonical repository, candidate and CLI directories and
does not constitute AXMB or Live acceptance. After the original runs, the
generalized script was executed against all three installed CLI packages;
see RESULTS for identities, isolation controls and output hashes. A failed or
unknown outcome retains the synthetic directory for inspection.

To reproduce using private, newly created HOME and TMPDIR paths, set `REPO` to
the canonical worktree path, `SDK` to the installed official MCP SDK directory,
and `FIXTURE` to the synthetic Scene fixture. Set `AREA` and `CLI_DIR` to the
canonical paths in this table and execute once per row:

| Package | AREA | CLI_DIR |
| --- | --- | --- |
| baseline | `$REPO/out/w14-baseline` | `$REPO/out/w14-baseline/cli-install` |
| candidate | `$REPO/out/w14-candidate` | `$REPO/out/w14-candidate/cli-install` |
| old | `$REPO/out/w14-candidate` | `$REPO/out/w14-old/cli-install` |

```sh
HOME="$PRIVATE_HOME" TMPDIR="$PRIVATE_TMP" node \
  "$REPO/verification/w14-install/native-file-client.mjs" "$SDK" "$FIXTURE" \
  "$CLI_DIR/axiom-cli-macos-arm64/bin/axiom" "$REPO" "$AREA" "$CLI_DIR"
```

The private TMPDIR must be readable and writable under the selected AREA, and
the profile must be checked to reject a known source read and non-loopback
network connection while allowing the selected installed CLI. Stop and inspect
the retained directory on any failure; do not automatically replay a write.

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

`native-client-driver.c` and `native-client.py` are an independent macOS
headless application for the installed Native C ABI. The C driver links the
installed public header and framework; the Python shell owns the AXMB
container and atomic no-replace publication. It never opens a managed store or
borrows a W5 lease. The editable input must be a closed, synthetic, explicitly
authorized W5-exported project named `new.axiom`, with the known document,
shape and resources described in RESULTS. `native-client-reopen.mjs` then
reopens its output through the installed exclusive W5 service and official
MCP client, checking objects, resources, PNG and both file hashes. The W5
producer must be stopped before starting the independent client; the W5
reopener starts only after that client exits. The scripts use new output names
and do not automatically replay an uncertain operation.

The following records the macOS run; use a **new** run directory and acquire
the coordinator's exclusive build/browser window before compiling or running.
Verify the install manifest, source revision and SDK binary against trusted
handoff values, and use only a private test copy of the previously closed W5
output. `$SOURCE` below is the worktree, and `$CANDIDATE` is its isolated
candidate directory containing the installed `native-sdk`, `generated-host`
and retained W5 drill. The profile uses no ambient source files at runtime.

```sh
SOURCE="$(pwd -P)"
CANDIDATE="$SOURCE/out/w14-candidate"
RUN="$CANDIDATE/native-client-new-run"
EXPECTED=3231dec166d958b6e2f9fc4f99073b1ac5a15aca67a17595e0a22cad36b7b940
mkdir -m 700 "$RUN"
mkdir -m 700 "$RUN/home" "$RUN/tmp" "$RUN/projects"
cp "$SOURCE/verification/w14-install/native-client.py" "$RUN/client.py"
cp "$SOURCE/verification/w14-install/native-client-reopen.mjs" "$RUN/reopen.mjs"
cp "$CANDIDATE/upgrade-rollback-run/projects/new.axiom" "$RUN/projects/new.axiom"
test "$(shasum -a 256 "$RUN/projects/new.axiom" | cut -d ' ' -f 1)" = "$EXPECTED"
clang -isysroot /Applications/Xcode-27.0.0.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX27.0.sdk \
  -std=c11 -Wall -Wextra -Werror -I "$CANDIDATE/native-sdk/include" \
  -F "$CANDIDATE/native-sdk/lib" "$SOURCE/verification/w14-install/native-client-driver.c" \
  -framework axiom -Wl,-rpath,"$CANDIDATE/native-sdk/lib" -o "$RUN/native-client-driver"
python3 "$SOURCE/verification/w14-install/isolation-probe.py" \
  --source "$SOURCE/CMakeLists.txt" --candidate "$CANDIDATE/native-sdk/native-manifest.json" \
  --user-root /Users/qing --candidate-root "$CANDIDATE"
BASE="(version 1)(allow default)(deny file-read-data (subpath \"/Users/qing\"))(allow file-read-data (subpath \"$CANDIDATE\"))(deny file-write* (subpath \"/Users/qing\"))(allow file-write* (subpath \"$CANDIDATE\"))"
CLIENT_PROFILE="$BASE(deny network-outbound)(deny network-inbound)"
/usr/bin/sandbox-exec -p "$CLIENT_PROFILE" /bin/cat "$SOURCE/CMakeLists.txt" >/dev/null  # must fail
/usr/bin/sandbox-exec -p "$CLIENT_PROFILE" /bin/cat "$CANDIDATE/native-sdk/native-manifest.json" >/dev/null  # must pass
HOME="$RUN/home" TMPDIR="$RUN/tmp" PYTHONDONTWRITEBYTECODE=1 PYTHONNOUSERSITE=1 \
  /usr/bin/sandbox-exec -p "$CLIENT_PROFILE" /usr/bin/python3 "$RUN/client.py" \
  "$RUN/native-client-driver" "$RUN/projects" "$EXPECTED" independent > "$RUN/client-2.log"
HOST_PROFILE="$BASE(deny network-outbound)(allow network-outbound (remote ip \"localhost:*\"))"
HOME="$RUN/home" TMPDIR="$RUN/tmp" PYTHONDONTWRITEBYTECODE=1 PYTHONNOUSERSITE=1 \
  /usr/bin/sandbox-exec -p "$HOST_PROFILE" node "$RUN/reopen.mjs" \
  "$CANDIDATE/generated-host" "$CANDIDATE/native-sdk" "$RUN" > "$RUN/reopen.log"
```

The exact macOS SDK path above was present on the tested machine; select the
installed system SDK when reproducing elsewhere. Confirm sandbox controls and
both process exit statuses before treating outputs as evidence. If publication
or process outcome is unknown, stop, inspect and read back existing files;
do not replay against the same names. The test client is not a general-purpose
file importer, GUI application, or platform qualification suite.
