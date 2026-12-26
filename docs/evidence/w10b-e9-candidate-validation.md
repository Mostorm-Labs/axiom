# W10B candidate e9c8bfa4 and W10A integration

The frozen product source is `e9c8bfa4af681ff7f34978ee4f5573715bd18e85`,
a direct child of `71ddb43ee83666227db2d8a610f59931d2497ba6`. All newly
built SDK manifests report this revision, clean state and unqualified local
SDK `2.10.0.0` (Build 0). Historical d37 and 0ac results in earlier W10B
evidence are separate batches. This evidence and its integration commit do
not change the frozen product source used for these packages.

Local outputs, full manifests, commands and logs are retained outside the
task tree at `/Users/qing/orca/artifacts/axiom-w10b-e9c8bfa4`:

| Artifact | SHA-256 |
| --- | --- |
| `web-assets/axiom-sdk-js.zip` | `018279226e37f019051502fd14e8b8a29bac0acb99d7b6e1db7635127c40488b` |
| `web-assets/axiom-demo-web.zip` | `762198e6ed279f9b8352fabad143a56347afe8536135209b152463ce185bdac5` |
| `mcp-candidate/axiom-mcp.tgz` | `750429434d2a4b9940bee014d9d0932eae5e1d1ddfad25209126498847b31040` |
| `mcp-consumer/mostorm-axiom-2.10.0.tgz` | `57a1eb6265a5dcf3e42ac95f14d2aec06cab1f4d879afd093635bb2302cb9864` |
| `axiom-macos-sdk.tar.gz` | `2a6355d01a9e04163d7a96c43a1cbf9e80140949db389f63a9cc872ee90e5430` |
| `axiom-ios-sdk.tar.gz` | `5303aa5cae08759c88f38d36c155873b1aae50404508a10aee1be3f7e3630203` |
| `axiom-android-sdk.tar.gz` | `9b0462f28e39a4fd375ce5263d9b7e375624b56e3f6df2fb7cf66bce09bf944c` |
| `axiom-cli-macos-arm64.zip` | `c5429172ad62eace5c06359efa31e8f2b1a1006feb53adb641609bb9ddcb195a` |
| `mostorm-axiom-live-0.2.0.tgz` | `b9e0d14bfc98e4a5d0fe57ca78d8f8b71adba77915dc9cca07f75ef77620e9e5` |
| `protocol/mostorm-axiom-protocol-2.10.0.tgz` | `0de3a77539b68d080162467fc79f5ba17de1578ae73c7940afa2906403d94940` |

The three Native SDK tarballs were extracted and all 23 macOS, 21 iOS and 19
Android manifest file hashes checked (`native-archive-verify.log`). The macOS
framework and CLI signatures are local ad hoc signatures, not notarization.

## Local checks and scope

- `web-build.log` records the complete non-publishing SDK/Demo build, ZIP and
  npm extraction, Web browser/CPU worker/fence/background/image/identity
  checks. Real Chrome 159.0.8154.113 exited 0 in the recorded browser tests;
  evidence JSON and full stderr sidecars are under `web-build/evidence`.
  No task Native build ran during this Web acceptance. Prior real concurrent
  Chrome watchdog exit 2 remains documented in
  `w10b-chrome-shutdown-diagnosis.md`; its cause remains unproven and this
  independent run does not establish a fix. Nonzero browser exit remains a
  failed check.
- Same-source TS MCP built and tested (`mcp.log`), then both tarballs were
  independently installed and the real stdio consumer created, patched,
  saved, reopened, and rejected duplicate output (`mcp-consumer/test.log`).
- macOS arm64 public Native C headless consumer created and queried a shape,
  imported a resource and wrote a PNG (`native-macos-test.log`). macOS CLI
  passed 23 CTests and extracted signed CLI package verification plus real MCP
  client and file-connection tests (`cli-ctest.log`, `cli-package-verify.log`,
  `cli-mcp-clients.log`, `cli-mcp-files.log`).
- iOS 26.2 arm64 simulator on an isolated iPhone 17 Pro passed the Native
  public-header Metal attach, four-object presentation, ten frames, snapshot
  and 1000-object reload (`ios-metal-test.log`). Android API 34 arm64 emulator
  loaded the installed Native SO and passed headless shape write/query,
  resource and PNG checks (`android-headless-test.log`). Physical devices were
  not tested.
- Live passed 20 source and 19 installed package tests with mocked transport
  and controller; no real host integration is implied. Protocol passed 20
  packaging tests plus independent installed consumer TypeScript checks,
  20 native SemanticCodec operation round trips and unknown-field rejection
  (`protocol-tests.log`, `protocol-consumer.log`). An initial invocation of
  native fixture verification was out of order, before its generated roundtrip
  files existed; its nonzero result is retained as `protocol-consumer-initial.log`.

The host is macOS arm64 with Xcode 27.0/Apple clang 21.0.0, CMake 4.0.1,
Ninja 1.11.1, Python 3.12.14, Node 22.14.0, Emscripten 6.0.6/Node 24.19.0,
Android NDK 27.2.12479018 and locked prebuilt Semantic/Skia SDKs. See the
preceding W10B evidence for detailed offline reproducible commands. The new
logs provide actual invocations, build directories and runtime observations.

## Windows formal receipt, same candidate

The original Windows worker's formal receipt, relayed by the coordinator,
reports Windows x64 `2.10.0.0`: CLI CTest 11/11; extracted CLI creation,
modification, save, reopen, PNG and real MCP stdio; and a package-external
Native C consumer that loaded the extracted Native DLL and passed write/read,
PNG and resource assertions. CLI and Native DLL copies each had SHA-256
`3a8b97b05de0664be81e431e1944ebd60f9ccab00eff54bbede7503c98ea4661`.
The separate Windows SDK DLL had SHA-256
`dd1221dcd7e43b3b2db97c890bcd956619a6947e8c0a5f2c0b50242698208fa6`
and passed ABI v1 checks. ZIP hashes from the receipt: CLI
`43184075f4173d6f0d7a71c3009a3677225e9c5672b87d8188b227b6e6553de6`, Native
`da8ee3570cea92c06dbd048523fde448c4bf422a5dfbb2d799acc529ecccd03b`, and
Windows SDK `c47268d051ed65a0d0b290cb7d0162449a35f247d14338b58bf35db2146166ed`.
This was not rerun locally; archive locations and detailed original logs are
held by the Windows task/coordinator. RNW offline dependencies, installation
identity and DLL hash were checked, but the new RNW host's final build exit,
RNW graphics and HWND drawing are unverified. This does not establish deployment.
Windows CLI Live is non-default and unverified: the preceding `71ddb43ee`
baseline already used POSIX-only main/Live/supervisor sources and did not
support an MSVC Windows Live build. The new Windows argument vector also does
not match `shared_entry`'s `char**` when explicitly enabling Live, so that
configuration must not be represented as supported or tested.

## Integration and CI


On 2026-12-25 the fetched `origin/integration/axiom-w10-w24` was
`9f74779624a17c5495878995abc53e50b13035c0`, including W10A. A read-only merge
of it with the product candidate yielded tree
`1f675cbbb44e3ecab34f24394a2b96e302213ce8` without textual conflicts. An
external archive of that exact tree (`integration-tree`) and the real e9 Web
SDK passed W10A's controlled server burst: 3 rounds of 40 requests, backlog
128 (`integration-server-test.log`).

The same tree and real e9 SDK then **failed** W10A's
`verification/web-cli/browser.test.mjs` on the first real Chrome run, with no
concurrent task native compilation: the page remained `Starting SDK…`, while
`internal/anchor-layer.mjs` and `api/internal/scene-json.mjs` failed with
`net::ERR_CONNECTION_RESET` (`integration-web-cli-browser.log`). Exit was 1.
The burst pass does not override this failure; no retry or relaxation was
used. This is a tree-only integration attempt, not a merge commit, and the
problem is handed to the W10A owner. Do not merge until it is resolved and
integration revalidated on the latest base.

At the last read of e9 PR checks, no check reported a failure, but numerous
checks were queued or running, including the Web, Windows, iOS and macOS jobs;
review threads were empty. The prior `71ddb43ee` run's iOS bundle was cancelled,
leaving its dependent Apple and aggregate gates failed; its logs alone do not
establish why that bundle was cancelled. Final CI and review on the eventual
integration head remain required. The PR remains draft.
