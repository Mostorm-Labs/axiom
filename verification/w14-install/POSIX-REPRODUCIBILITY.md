# W14 macOS independent-client reproduction

This document describes the synthetic macOS run, not release or platform
qualification. At `1252603073b87d190f26389f62bd194393b8e598`, the checked-in
POSIX probes still require `099372fee96a421a025acc50fbe95712770a3edb`. They
cannot check a `125260` SDK without a separately staged revision adaptation.
The preparation tool alongside this document preserves those original probes
and requires an independently supplied full revision; do not take the expected
revision from a tested binary, manifest, package or receipt.

## Sources and boundaries

| Role | Clean source revision | Native SDK | W5/MCP role |
| --- | --- | --- | --- |
| Historical current side | `099372fee96a421a025acc50fbe95712770a3edb` | 2.11.0.0 | Historical W5; MCP 0.7.0 |
| Old side of each round trip | `e9c8bfa4af681ff7f34978ee4f5573715bd18e85` | 2.10.0.0 | Old-source W5 repack; MCP 0.6.0 |
| Candidate current side | `1252603073b87d190f26389f62bd194393b8e598` | 2.11.0.0 | Same-source W5; MCP 0.7.1 |

Both historical commits are ancestors of the candidate. The old W5 repack
uses `repack-old.py` and a `0.0.0` local label; it is not a claim of a
historical publication. The original POSIX scripts at the candidate revision
are the historical probes: use them unchanged with the `099372` artifacts.
The generated candidate copies change only the expected source revision and
still assert both exact revision and `dirty=false`. Do not mix source trees,
SDKs, hosts, dependency locks, synthetic stores or receipts across roles.

The candidate's two original probe SHA-256 values are:

* `native-client.py`: `0e1b5a03e319404f6afa72f75f4d1ceaa911ea6f6204695f81f3792e10c314b2`
* `verify-fresh-input.mjs`: `bbf6a0cdba70874f5f6c93fa448fa26d5fd1b5eac299cb491c4729dc5ca44686`

For this candidate, the generated copies in the recorded run had SHA-256
`b7537a6f562d481a27b58f04619bbdacd52349355ec7d4cecf1b3b8c92038057` and
`0350b29001ece369507f632ff76d6e6786e8621c4cfe8e7fcd789f8d17ae9a2d`
respectively. The original run used a separate, then-unmerged preparation
commit; this document and tool are a new reviewable increment, not evidence
that the preparation commit was integrated. A new source change requires
reviewing the source hashes and adaptation again.

The W6 synthetic fixture `verification/w6-project/fixtures/axis-web.axiom`
has SHA-256 `65e2261dd6565641eaca58964f98724641e6dc97697469e5e1b93ef9fab44a6b`;
the CJK font `assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf` has
SHA-256 `2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b`.
Both are the same Git blobs at `099372` and `125260`.

## Build and install prerequisites

Use separate clean checkouts at the three exact revisions and verify `HEAD`,
tree and `git status --porcelain` before each build. Capture the source
identity independently of the artifacts. Use Node 24.18.0, a trusted Python,
the locked core dependencies and the repository's Semantic and Skia SDK
resolvers. Resolve the target with `tools/setup_build_environment.py --semantic
--target macos-arm64 --offline --status`; build each SDK with the respective
checkout's `tools/release/build_native_sdk.py --target macos-arm64 --offline
--macos-adhoc-sign --build <new-build> --output <new-install>`. Verify every
manifest entry, version, full source revision, `dirty=false`, signature and
Runtime `readBuildInfo()` independently. Build the matching CLI against that
install and the locked JSON headers as in `tools/axiom-cli/README.md`.

For `099372` and `125260`, prepare isolated TypeScript build dependencies
using that source's `verification/w13-native-mcp/prepare-typescript.py` and
then use its `tools/release/headless_package.py --dependencies <node_modules>
--output <new-stage>`. For the `e9c8bfa` W5 host, use this verification
checkout's `verification/w14-install/repack-old.py --old-source <clean-e9>
--dependencies <old-node_modules> --output <new-stage>` and the exact
historical dependency instructions in `verification/w14-install/README.md`.
Pack each stage locally with scripts disabled. Use this checkout's
`make-consumer-lock.py` with each matching source's original MCP lock, the
independently pinned full revision and the host tarball in the required sibling
`packs` directory. Install each into a new consumer with `npm ci --offline
--ignore-scripts --no-audit --no-fund`. Verify each installed host with its
`bin/verify.py`, explicit revision and SDK version. Compare every locked
runtime version, resolved URL and integrity against the corresponding source
lock. Build dependency preparation does not prove the runtime consumer lock.

The accepted Semantic and Skia locks, a suitable toolchain and all locked
dependency packages must be available. If an offline cache misses an entry,
record the failure, obtain only the locked public dependency under the
repository dependency policy, then repeat the offline install in a fresh
directory. Do not rebuild the Semantic or Skia SDK from source. A fresh
same-source host build is reproducible from source inputs; exact received npm
tarball bytes are not committed and require independently verified archives.
The received candidate MCP archive SHA-256 was
`85a57594ec102fac579c29cb9fd2b0ea135831fcc99933a763f837d4807762aa`;
the received Scene facade archive SHA-256 was
`1a9f15cc68c1eb4505b087e347be22088fd00ff32981574eba931aec33160bf0`.
The facade contains no WASM.

## Select the probes and run separately

Let `VERIFY_TREE` be a clean checkout containing this verification increment,
`CANDIDATE_OUT` an existing private directory under its `out/`, and use a
fresh destination name. On an explicitly authorized macOS test window, stage
the candidate copies with the externally trusted source SHA:

```sh
python3 "$VERIFY_TREE/verification/w14-install/prepare-posix-probes.py" \
  --expected-revision 1252603073b87d190f26389f62bd194393b8e598 \
  --output "$CANDIDATE_OUT/probes"
```

Inspect `probe-manifest.json` and compare both generated scripts to the
originals. Only the single expected revision constant in each may change.
If the integration base or merge changes, use its new independently trusted
full SHA and reverify all affected product inputs. Preserve the original
fixed-revision probes for the historical run.

For each run separately, follow the POSIX fresh-replay procedure in
`verification/w14-install/README.md`, including its sandbox calibration,
private HOME, no-overwrite output names, source-read restrictions and
loopback-only host networking. Use the matching installed consumers/SDKs and
the same-run W6 source, generated project and producer receipt. The sequence
is `upgrade-rollback.mjs`, selected `verify-fresh-input.mjs`, independently
compiled `native-client-driver.c` linked to that run's SDK, selected
`native-client.py`, then `native-client-reopen.mjs`. Every step must pass
before the next; inspect a failed or unknown write without replaying it. Use a
fresh private short TMPDIR for local Unix sockets: the recorded long path
exceeded macOS `sockaddr_un.sun_path` and the corresponding `shared_product`
startup failed; a short-path rerun and full 23-test CLI suite passed.

The following makes the call boundaries explicit. `STAGED` is the private
allowed directory containing byte-verified copies of the candidate's
`upgrade-rollback.mjs`, `native-client-driver.c`, `native-client-reopen.mjs`
and W6 fixture, plus the selected original or generated probes. `OLD_CONSUMER`
and `OLD_SDK` are the verified `e9c8bfa` pair; `CURRENT_CONSUMER` and
`CURRENT_SDK` are the verified `099372` or `125260` pair for this run. `RUN`
is a new private directory; `RUN/producer` must not exist. Run the producer,
proof and reopen commands under the calibrated host profile, and the client
command under the README's separate no-network client profile. Preserve
stdout, stderr and exit code for each command and stop on any failure.

```sh
node "$STAGED/upgrade-rollback.mjs" "$OLD_CONSUMER" "$OLD_SDK" \
  "$CURRENT_CONSUMER" "$CURRENT_SDK" "$STAGED/axis-web.axiom" \
  "$RUN/producer" > "$RUN/producer.json"
node "$STAGED/verify-fresh-input.mjs" "$CURRENT_CONSUMER" "$CURRENT_SDK" \
  "$STAGED/axis-web.axiom" "$RUN/producer/projects/new.axiom" \
  "$RUN/producer.json" > "$RUN/proof.json"
mkdir -m 700 "$RUN/client" "$RUN/client/projects" "$RUN/client/home" "$RUN/client/tmp"
cp -n "$RUN/producer/projects/new.axiom" "$RUN/client/projects/new.axiom"
clang -isysroot "$(xcrun --sdk macosx --show-sdk-path)" -std=c11 -Wall -Wextra -Werror \
  -I "$CURRENT_SDK/include" -F "$CURRENT_SDK/lib" "$STAGED/native-client-driver.c" \
  -framework axiom -Wl,-rpath,"$CURRENT_SDK/lib" -o "$RUN/client/driver"
INPUT_SHA=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["inputSha256"])' "$RUN/proof.json")
python3 "$STAGED/native-client.py" "$RUN/client/driver" "$RUN/client/projects" \
  "$INPUT_SHA" independent > "$RUN/client/client-2.log"
node "$STAGED/native-client-reopen.mjs" "$CURRENT_CONSUMER" "$CURRENT_SDK" \
  "$RUN/client" "$RUN/proof.json" > "$RUN/client/reopen.log"
```

The proof-supplied `INPUT_SHA` is the synthetic project content hash; it is
not the independently trusted SDK revision. Do not reuse proof or producer
output from an earlier run, even if the input fixture is identical.

In the recorded run both separate producers completed old→new→old with object
counts 2→3→4→5. Each same-run proof, independent C ABI edit/publication and
subsequent W5 reopen exited 0. Source revision and `dirty=false` were verified
by each probe; the candidate's expected SHA was supplied independently. The
stored AXMB hashes are run-specific and are not reusable proof for another
run. These checks do not establish Windows original-old-host rollback,
third-party product UI, full Web/WASM SDK, Linux, or power-loss durability.
