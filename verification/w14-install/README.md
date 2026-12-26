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
