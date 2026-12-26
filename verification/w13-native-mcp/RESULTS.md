# W13 macOS comparison and remaining platform coverage

2026-12-26, macOS arm64, Node 22.14.0, MCP SDK 1.32.3. Both runs used a
same-source Native CLI/SDK and TypeScript server/SDK facade, and the fixture
SHA-256 `e5c43f767d75cfdf2f984d55d75b26470aaadcb0b40915ba810e043bcba15ea6`.
The client is the official MCP SDK `Client` using `StdioClientTransport`;
this is not a test of a product's interactive client. The input is a small
synthetic Scene draft in separate local directories. Timings are end-to-end
resident tool calls in milliseconds, sequential on one machine; not a speed
claim for other workflows, real documents or platforms.

The original product baseline was `1d43324ab5e5dd06510fdabe76b5860745e95ad9`;
its candidate build revision `f03984b50c37f58c43c0c8b7b463083b573e6ca2`
adds only this verification directory. The newer integration baseline
`a127f7c4fc8d599359de903e393e34b6793e5220` was merged with that task commit
into `e26fc1d24039c5bba14f42493626dcefcfdf89d5`, and both sides rebuilt.
The second run is the local merged-tree result; subsequent evidence-only
changes do not change the tested source. Each SDK manifest reports macos-arm64,
2.11.0.0, dirty=false, `NOT_QUALIFIED`, local ad hoc signature, and its
respective build revision; all 23 manifest-listed file hashes were verified.
Neither SDK is a release package. Locked Semantic resolved from Store offline;
locked prebuilt Skia was downloaded and verified, not rebuilt. The TS side
uses the source-profile facade and API, staged with the repository CMake path
rewrites, and the locked public npm dependencies. No Web WASM was built or used.

| Source / entry | Samples per operation | Patch p50 / p95 / p99 | Read p50 / p95 / p99 |
| --- | ---: | ---: | ---: |
| Original Native | 100 | 0.179 / 0.298 / 0.591 | 0.121 / 0.186 / 0.519 |
| Original TypeScript | 100 | 0.145 / 0.297 / 0.667 | 0.112 / 0.185 / 0.313 |
| Merged Native | 100 | 0.128 / 0.179 / 0.377 | 0.091 / 0.134 / 0.327 |
| Merged TypeScript | 100 | 0.149 / 0.261 / 0.643 | 0.117 / 0.272 / 0.417 |

All 400 writes and 400 reads passed full scene and revision comparison; both
entries produced final scene SHA-256
`6a68c60ada80c2dc2475995e8763d206d2aee7e208705bb5aa671b1a5f9c8201` in
both runs. Stale revision and duplicate output returned `STALE` and
`OUTPUT_EXISTS`; invalid arguments returned `INVALID_ARGUMENTS` on Native and
MCP SDK validation error -32602 on TypeScript. Native alone advertises
`render_draft`. The W11 comparison passed tool descriptions, content, stale,
invalid, duplicate-output and malformed-input checks; W11's injected
post-publication cleanup failure reported an unknown result with output present.
In each W13 fault drill, the relay forwarded a Native save and discarded its
actual response, the client timed out, read the live draft and saved file, then
stopped Native and opened the saved file through TypeScript without replay.
That injection establishes neither crash nor power-loss durability.

| Candidate SHA-256 | Original | Merged |
| --- | --- | --- |
| Native CLI | `654e47acc4a316de47eb8439e98fe1734222afcdb859a819f42af89d477268dc` | `5513c29e57ec656879554aa0ca2d39cfb7f355473f2702c499d907803d72f016` |
| Native framework binary | `cb8c7d85bf73fd152e4108e391027dfc553d500e2cfb15d066c0f875c891ee7d` | `b1f89495e566400ccce7fe18aab676dec1e5949a900b04566618276d344db936` |
| Native manifest | `2d7e7382b67d034b562524cfacf1c7f50fb0d7bee11b2963c1b24a0777fc3bcc` | `2f5594f07724956a517908fe71d177360e56f3afa344edb7d855511083f363cf` |
| TS server.js | `13d529ed087576a149a89179b49d715defb8d7fc9837825335daa35873dbd284` | `2afb3478e41996d99e5a379db059edb7e29ba3e30714c895c46d24fba9ea0cdf` |
| TS source facade scene validator | `4909fcf986252a261ec0056e8d5262b1c7644b5884648cacc7c009e836b19b34` | `14fd385f43f50d57e7b0189f26cfed180429049f30dd2fdaf31d34b352108182` |

See README for the executable commands and fault boundaries. The source-profile
preparation script was independently run offline and produced byte-identical
merged `server.js` and scene validator to the tested files. The local host has
no Docker, Podman, Lima or qemu-x86_64; no emulated Linux result is claimed.
No real Windows or Linux execution is evidenced here. Windows x64 is being
coordinated separately; Linux's accepted full Skia/Native SDK build target and
real host remain missing. Live and W12 session behavior, production clients,
large documents, cross-process crash recovery, power-loss durability, remote
transport and release packaging remain unqualified. W14 owns any platform
default switch; this task does not change it.

## Installed MCP and full SDK follow-up

A further macOS arm64 run used the actual installed npm packages, rather than
the source-profile SDK used in the table above. A full Web SDK was built from
clean `6e5cbda7f2b471562842b9cac7c5fc280af92771` using Emscripten 6.0.6,
locked Web Semantic SDK and the verified prebuilt Web Skia SDK. This commit
differs from the Native build revision `e26fc1d24039c5bba14f42493626dcefcfdf89d5`
only in the three W13 verification files; product source is byte-identical.
The SDK ZIP's revision, version and all files were verified using the existing
`tools.ci.test_mcp_sdk.extract_verified` path before local npm packing. The
installed SDK manifest's 48 file hashes were checked. The locally built MCP
0.7.0 tarball and SDK 2.11.0 tarball were installed into a separate consumer;
there was no publication.

| Artifact | SHA-256 |
| --- | --- |
| Web SDK ZIP | `c7e5585ed7fa061f4599a8610a3234689370c3a5df230a08322bf0e08ab1d04c` |
| Web SDK npm tarball | `d74e5ec557f8629c822b43d405b3286d4244541ad3fa068f1e54a81db49a54ed` |
| MCP npm tarball | `81abc8b953e354f61e34b6fd152987582364087c19403f94b2bb2231895d693d` |
| Installed Web WASM | `ce48b4dedeb836d16d75a42ab0efeb71392bc2a89249b7eebb1dfb033e7c83cf` |
| Installed MCP server | `2afb3478e41996d99e5a379db059edb7e29ba3e30714c895c46d24fba9ea0cdf` |

The installed package's bin passed its external official-client create, patch,
save, reopen and duplicate-output check. Its Live bridge check used a mock
Controller; it is not Live integration evidence. The W13 official-client
comparison against the installed server and the matching Native build passed
100 patch/read pairs per side, all content and error checks, and the same
response-loss/readback/explicit TypeScript rollback drill. Nearest-rank
p50/p95/p99 in ms: Native patch 0.101/0.148/0.227, Native read
0.066/0.119/0.270, TS patch 0.159/0.329/0.650, TS read
0.126/0.189/0.414. The final scene digest matches the earlier runs. These
file-draft calls load the installed JS facade's Scene validator, but **do not
execute Web WASM** and do not commit to a Runtime document.

Separately, the official Native MCP file client exercised `render_draft`
with the real Native framework, checked PNG signature/metadata, write/read,
Chinese text and path, no overwrite and unchanged source. This rendering path
really loads the Native Runtime; it is not a TypeScript render comparison.
A separate real Chrome 159.0.8154.113 test loaded the installed SDK's WASM and
ran `verification/web-commands/browser.test.mjs` (1 passed, zero skipped):
real Controller operations, read/write and PNG, atomic and partial results,
injected lost-response readback and no blind retry. The Web command API was
called directly in the browser, not through the installed MCP server. This
proves neither MCP Live end-to-end nor persistence, production UI or Linux and
Windows execution. The initial `npm pack --prefix` attempt used the wrong
working-directory convention and failed with ENOENT; the recorded packages
were built successfully using explicit package directory arguments.

## Windows TypeScript file-helper limitation

The coordinator relayed an actual HIMEKO Windows 10 x64 result for source
`1d43324ab5e5dd06510fdabe76b5860745e95ad9`: TS MCP 0.6.6 initialized and
listed eight tools, while `open_board` and `query_board` returned
`FILE_OPERATION_FAILED` without changing the fixture; W11
`file_outcome_test.py` also failed. The worker reported Python 3.12.10 lacks
`O_DIRECTORY`, `O_NOFOLLOW`, `O_NONBLOCK` and `dir_fd`. This is a reported
platform result relayed by the coordinator, not a local Windows run. The later
interpreter and helper checks are recorded below; package artifact hashes and
full candidate revisions remain pending.

The helper in the 0.6.6 baseline, the `a127f7c4fc8d599359de903e393e34b6793e5220`
0.7.0 source, and the macOS-installed 0.7.0 package's `dist/files.py` is
byte-identical, SHA-256
`a934e9dbdb72906f4d20ed74c02db9a0138df2e9f9d807eafad9da536f54335c`.
Between those source revisions, `server.ts` changed only its MCP-reported
version, from 0.6.6 to 0.7.0; the file outcome test is unchanged. Thus the
macOS installed 0.7.0 pass does not establish Windows file support and a
version bump alone does not remove this limitation.

The Node server launches `python3` per file operation. The helper opens the
granted directory with `O_DIRECTORY|O_NOFOLLOW`, checks its identity, opens
reads relative to the handle with `O_NOFOLLOW|O_NONBLOCK`, and creates and
fsyncs a temporary file before a no-replace, directory-relative hard link.
Missing `O_DIRECTORY` or `O_NOFOLLOW` raises `AttributeError` before the root
is opened, caught as `FILE_OPERATION_FAILED`; a missing executable can produce
the same public error. The later remote interpreter check below establishes
that the reported Python process did start for the tested environment. On macOS, a test-only
subprocess removed those three attributes before loading the installed 0.7.0
helper: both read and create returned `FILE_OPERATION_FAILED`, the source was
unchanged and no output appeared. This is a controlled simulation of missing
attributes, not a Windows platform test. W11's outcome test invokes
`sys.executable` directly and expects an injected cleanup failure **after**
publication; failure before opening the directory does not test that outcome.
The TS README explicitly requires POSIX operations and does not qualify Windows.

There is no Windows fallback in this TS helper. Do not remove flags, fall back
to unchecked path operations, replace the target, or automatically replay a
write. Native's Windows file adapter has handle-relative access, reparse-point
checks, a flushed temporary output and a no-replace publication path, but the
existence of that implementation is not Windows acceptance or an automatic
fallback. It must be independently verified on the target and does not make
TS capable of reopening there. If an already supported POSIX host is used for
TS recovery, stop/fence the old writer and inspect the authorized output and
actual content before any deliberate transfer or new write; never reuse a
foreign revision. HIMEKO reports no WSL distribution, and no alternative
Windows-hosted POSIX path has been qualified in this task.

### HIMEKO follow-up relayed by the coordinator

On Windows x64, both Native candidates reportedly completed 100/100 rounds.
In each candidate's injected lost-response case the worker reports exactly one
write and matching subsequent draft and file readbacks. These are Native
readback results: they do **not** establish a TypeScript file rollback. The
exact two candidate source/build revisions, artifact hashes, per-operation
latency distributions, complete client/error coverage, and the fault-injection
mechanism are still needed to identify and interpret those measurements.

The 0.6.6 and 0.7.0 Windows `dist/files.py` both matched SHA-256
`a934e9dbdb72906f4d20ed74c02db9a0138df2e9f9d807eafad9da536f54335c`.
The coordinator reports `where.exe python3` in the process environment and
Node `spawnSync` with the MCP SDK `getDefaultEnvironment` both resolved to the
same CPython 3.12.10 venv in the test tree. The SDK environment lacked
`PATHEXT`: there `where.exe python3` returned 1, `where.exe python3.exe` found
the same interpreter, and Node launched it successfully. On that interpreter
`O_DIRECTORY`, `O_NOFOLLOW`, and `O_NONBLOCK` were absent and
`os.supports_dir_fd` was empty. The helper's first flag expression raised
`AttributeError`. Direct helper read and create on **both** versions exited 1,
with empty stdout and `FILE_OPERATION_FAILED` on stderr; the input digest
`e5c43f767d75cfdf2f984d55d75b26470aaadcb0b40915ba810e043bcba15ea6`
was unchanged and no output file appeared. These direct helper checks do not
prove a complete 0.7.0 end-to-end result. The 0.6.6 end-to-end file failures
and W11 failure remain as previously reported. Neither a Windows TS file
comparison nor Native-to-TS file fallback passed.

### Platform decision and open evidence

macOS results cover the synthetic file-draft paths, the explicitly injected
response-loss rollback to installed TS, the separate Native render and direct
browser Web Runtime tests described above. Windows has the relayed Native
100-round/readback observations but lacks a usable tested TS file fallback and
cannot be marked as a passing Native-versus-TS switch. Linux has no real-host
execution or accepted full Native SDK/Skia target; it remains uncovered. W14
must separately accept each platform before changing the default entry; this
record does not change it. Confirmation is still needed for Windows source and
build revisions, manifest/CLI/TS package and helper hashes, client and command
line, latency sample counts and quantiles, loss-injection order, output and
security test coverage, and final worker receipt. No result implies power-loss
durability, real product UI, remote transport, or full Live qualification.
