# Axiom native Scene CLI (local candidate)

This standalone C++20 consumer reads and writes Scene JSON v1. It does not
read or write AXMB or `.axiom` documents. `new`, `validate`, `query` and
`patch` write Scene JSON files; they do not edit an open board or persist
Runtime operations. In a Native SDK build, `patch` imports the source into an
isolated Runtime, applies the requested operations through the public C ABI,
and verifies the complete resulting root order and readback before publishing.
`render` imports into a fresh, isolated headless Native SDK Runtime, checks
every commit and reads each object back before requesting a CPU PNG. Operations commit
independently; a later failure discards the isolated Runtime and publishes no
file. This is not a Runtime batch-atomicity or Axis durability guarantee.

The file validator covers the Scene v1 shape, text, connector and roundStroke
subset, including IDs, cross references and uint64 seed strings. Unknown
fields and kinds reject. Native import additionally requires translation-only
shape/text transforms and connector targets earlier in the input. Text needs
the exact default font identity and matching assets; SDK resource errors are
reported rather than substituted. Unsupported or non-round ink and other
document types reject. Import compares readback using the Scene contract's
float32/disabled-style projection. Input is limited to 64 MiB and 64 JSON
nesting levels. A successful validation alone does not prove importability.

Build against the locked repository dependency and an independently installed
Native SDK exposing `axiom_native_create_headless`. The SDK header and library
must come from the same build; this candidate is not a released SDK package.
The example path to the nlohmann-json include directory comes from the repo's
locked `nlohmann_json` 3.12.0 dependency in `deps.lock.json`:

```sh
cmake -S tools/axiom-cli -B /tmp/axiom-cli-build \
  -DAXIOM_JSON_INCLUDE_DIR="$PWD/.deps/nlohmann-json/single_include" \
  -DAXIOM_NATIVE_SDK=/path/to/native-sdk-install
cmake --build /tmp/axiom-cli-build
ctest --test-dir /tmp/axiom-cli-build --output-on-failure
```

For a local macOS arm64 candidate, `package_macos.py` validates the installed
SDK's manifest, including the nlohmann-json license used by the CLI, and copies
only the SDK install, CLI, licenses, documentation,
and synthetic examples. It requires strict code signature verification of both
the SDK framework and CLI before copying, after copying, and after extracting
the staged ZIP. It compares framework files, permissions and symlink targets
throughout, and publishes a ZIP and SHA-256 only after those checks pass; it
does not sign the SDK. `verify_macos_package.py` strictly verifies both
signatures again after a fresh extraction, then tests with network access and
child process execution denied by the macOS sandbox. These scripts require
Python only for packaging and verification; the CLI itself does not. Passing
signature checks does not establish notarization or release qualification. The
offline verification also round-trips Chinese text and a Chinese filename; it
does not establish CJK font availability or glyph rendering.

The native MCP server runs as `axiom mcp` on stdio, with an independent draft
per process. File access requires `--directory <absolute-directory> --target
<name> [--output <different-name>]`; names use ASCII letters, digits, `_` or
`-` followed by `.axiom.json`. `save_as` never replaces a file, and
`check_source` is a point-in-time comparison rather than an atomic lease.
Timeout or process exit leaves an in-flight outcome unknown: inspect state
before retrying. Cancellation cannot interrupt a synchronous Runtime call.

```sh
python3 tools/axiom-cli/package_macos.py --sdk /path/to/native-sdk-install \
  --cli /tmp/axiom-cli-build/axiom --cli-revision "$(git rev-parse HEAD)" \
  --output /tmp/axiom-cli-macos-arm64.zip
python3 tools/axiom-cli/verify_macos_package.py /tmp/axiom-cli-macos-arm64.zip
```

`test_package_signatures.py <sdk-install> <cli-binary>` tests preservation and
rejection of damaged framework and CLI signatures at packaging and extraction.
It creates and ad hoc signs a disposable SDK copy solely as a test fixture;
it never modifies, replaces, or qualifies the supplied SDK installation.

An SDK-less build permits file commands, but its `patch` only transforms the
Scene JSON value; it performs no Runtime verification. `render` fails with
`NATIVE_SDK_UNAVAILABLE`. On macOS, the binary expects the SDK framework at
`../lib/axiom.framework` relative to the binary. Copy the matching installed
SDK tree, including its licenses, then install this binary into `bin/` under
that tree with `cmake --install /tmp/axiom-cli-build --prefix <package>`.

```sh
axiom scene new --output empty.scene.json
axiom scene validate input.scene.json --json
axiom scene query input.scene.json --kind roundStroke --json
axiom scene query input.scene.json --id 11111111111111111111111111111111 --json
axiom scene patch input.scene.json --changes changes.json --output result.scene.json --json
axiom scene render result.scene.json --bounds '0,0,1200,900' --scale 1 --output result.png
cat input.scene.json | axiom scene validate - --json
```

Bounds are left, top, right, bottom in document units. `--assets` optionally
sets the Native SDK asset root. The ordered patch array contains
`{"action":"add","after":<object>}`, `{"action":"remove","before":<object>}`,
or `{"action":"update","before":<object>,"after":<object>}`. A before value
must exactly match the complete current JSON value, including fields that are
disabled for rendering; a missing object or mismatch is a conflict. Changes
are applied to an in-memory copy and the complete candidate is revalidated.
For Native SDK builds, updates support translation, shape style, plain text
replacement, or a single connector endpoint per operation. Other updates
reject before Runtime mutation.

`-` selects standard input or output. Two inputs cannot both use stdin. Output
to stdout contains only the requested JSON/PNG data; errors are structured JSON
on stderr. Other successes emit JSON on stdout; `--json` is accepted for
compatibility and output is always structured. File outputs are staged in the
same directory, fsynced and published using a no-replace hard link, so existing
targets, including symlinks, conflict. The parent directory is not fsynced and
power-loss durability is not claimed. Source changes by other processes during
reading are not fenced. Standard output cannot be rolled back after a write
error. There is no overwrite option.

Exit codes are 0 success, 2 invalid input/arguments, 3 unsupported version or
capability, 4 conflict/existing target, 5 I/O, 6 known SDK rejection or
readback mismatch, 7 unknown commit, and 8 SDK unavailable/internal failure.
The SDK's error code is preserved when provided. A transport failure after
dispatch has an unknown outcome inside the disposable Runtime; no output file
is published. SIGPIPE and other signals retain OS behavior.
