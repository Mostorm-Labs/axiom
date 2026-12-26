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
candidate identities, measurements and fault-injection mechanism were later
reported and are recorded in the final receipt below.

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
by themselves prove a complete 0.7.0 end-to-end result. The later worker
receipt separately reports 0.7.0 end-to-end failures, as recorded below.
Neither a Windows TS file comparison nor Native-to-TS file fallback passed.

### Platform decision and open evidence

macOS results cover the synthetic file-draft paths, the explicitly injected
response-loss rollback to installed TS, the separate Native render and direct
browser Web Runtime tests described above. Windows has the relayed Native
100-round/readback observations but lacks a usable tested TS file fallback and
cannot be marked as a passing Native-versus-TS switch. Linux has no real-host
execution or accepted full Native SDK/Skia target; it remains uncovered. W14
must separately accept each platform before changing the default entry; this
record does not change it. The final Windows receipt was relayed later and is
recorded below. No result implies power-loss
durability, real product UI, remote transport, or full Live qualification.

## Final Windows worker report

The following is the coordinator's relay of HIMEKO worker
`ctx_8c3b7dea756e`, **not** a local run or an independently inspected original
report. The reported `out/w13/report.json` SHA-256 is
`139289567aaeb5917264c822e8b780e76b261c2aa976a8970f38f82c0255fee4`.
Windows 10 19045 x64, MSVC 14.51, Node 24.18.0 and locked dependencies were
used for two separate clean builds of Native SDK 2.11.0.0 (`NOT_QUALIFIED`).
Each had 22/22 manifest file hashes verified, DLL C ABI version/source checks,
an independent headless C consumer, and CLI read/write/render checks. A prior
ctypes attempt lacked ICU in its host directory; a separately configured native
host passed, so the first attempt is not counted as a pass.

The worker reports Native MCP 0.1.0 using the official MCP SDK 1.32.3 Client
and StdioClientTransport. Each candidate used 100 resident `patch_board` and
100 `query_draft` samples, nearest-rank milliseconds:

| Clean source / TS version | Patch p50/p95/p99 | Read p50/p95/p99 | CLI CTest |
| --- | --- | --- | --- |
| `1d43324ab5e5dd06510fdabe76b5860745e95ad9` / 0.6.6 | 0.310 / 0.413 / 0.488 | 0.219 / 0.295 / 0.339 | 11/11 |
| `a127f7c4fc8d599359de903e393e34b6793e5220` / 0.7.0 | 0.294 / 0.420 / 0.509 | 0.214 / 0.290 / 0.371 | 10/11 |

| SHA-256 | Original | Integration |
| --- | --- | --- |
| SDK manifest | `e1cef506c4b6010b4924efa8f12dcb8a3b55ddf8f20d13dab9be45a28b412380` | `87e5af1cd3fa1898798134cfa88ee2ae8ab57634c732665685fe22f1f8d5b082` |
| Native CLI | `34c26d8107425f5174e7259875cb80cc5fb3bc489c47f856e35cfebc7c5ca45f` | `3a02ab0c8c290f0929b3e241d73e581a54ebe440752dd86b5791c8cd577dcde4` |
| Native DLL | `21cf509bca5b6aadce041b4171071677002659dbb156bf4cdd18dbd41069f259` | `dbe9912e72c615e3e64b13d84d41e00d76ba5a88fda03624177fd0859358fbde` |
| TS server.js | `13d529ed087576a149a89179b49d715defb8d7fc9837825335daa35873dbd284` | `2afb3478e41996d99e5a379db059edb7e29ba3e30714c895c46d24fba9ea0cdf` |

Both ICU files had SHA-256
`9f48c7f9c7c94d516a14870707e910ab94d75ae640ff6842c4af53276cd26ebe`.
The independent Native probe checked nine tools, full scene and revision per
round, `STALE`, `INVALID_ARGUMENTS`, and `OUTPUT_EXISTS`; final scene SHA-256
was `6a68c60ada80c2dc2475995e8763d206d2aee7e208705bb5aa671b1a5f9c8201`.
For each candidate a new sample moved the first object by 7: the relay sent
one save and dropped its actual response; after timeout -32001 at 1500 ms,
the worker read the live draft, revision and full output without replay. The
source remained unchanged and saved-file SHA-256 was
`a1f3e54d4f86516db1ad3f5be22ae2dc71026544b6733c14b6d96332e8218e53`.
After stopping Native, reopening through the corresponding TS server failed.
The Native checks also covered invalid paths, case-insensitive same name,
directory replacement, size limit, concurrent creates, no overwrite and an
existing CLI junction target. Full reparse-point coverage, actual power loss,
Live, production clients and Runtime document persistence remain untested.

Both actual TS stdio entries initialized and listed eight tools, but
`open_board`, `query_board`, and fallback reopen returned
`FILE_OPERATION_FAILED`; successful file rounds were zero. Both W11
`compare.py` and `file_outcome_test.py` exited 1, the latter before publication.
The cross-entry `compare.mjs` invocation exited at the TS open and emitted no
complete JSON, so the independent Native samples are not a passing comparison.
The integration CTest failure was `command_contract_vectors`; its local
diagnosis and correction are described below. Linux remains uncovered.

The worker reported the cross-entry command below for each `$i` in 1 and 2;
its standalone Native observations used `node out/w13/native-probe.mjs $i`.
The retained `native-probe.mjs` in this directory is an independently written
reproduction of the described workflow, not a byte-identical copy of that
unretained worker script.

```text
node out/w13/verification/w13-native-mcp/compare.mjs out/w13/ts$i/mcp/node_modules/@modelcontextprotocol/sdk out/w13/cli$i/bin/axiom.exe out/w13/ts$i/mcp/dist/server.js tools/axiom-cli/examples/scene.json out/w13/tmp 100
```

## Merged command contract diagnosis

On macOS, `python3 tools/command-contract/generate.py --check` passed because
it checks generated artifacts against the source contract. The separate
`verification/command-contract/test_contract.py` failed at its Live name
assertion: its literal-call regex saw 20 of 22 commands and missed two entries
registered by the loop in `live-stdio.ts`. The detection was changed to match
literal tuple entries only when they are bound to the actual registration loop;
it still requires the entire generated name/description set and checks the
loop methods against the contract. Four negative/positive regression checks
cover removing each loop entry, removing its registration, and a wrong method.
The Native draft-vector test then passed all eight corpus cases locally; the
targeted `command_contract_vectors` CTest passed 1/1. This does not rewrite
the reported Windows integration result of 10/11.

A real official MCP client connected to the opt-in installed TS Live stdio
server, discovered all 22 contract tools plus two P1 extensions and checked
their descriptions. `live_intent_preview` and `live_intent_transform` each
rejected an absent target before dispatch. Separately, the existing
`w16-native-gateway.test.mjs` actually invoked both through the Gateway against
a real macOS Native owner; `intent-mcp.test.mjs` checked session ownership and
unknown-result readback with a simulated RPC. Both passed. The Live Gateway and
opt-in Live stdio use `registerLiveRpcTools`; the default file-draft stdio does
not expose those Live tools. This evidence shows a verification detector defect
for these tested paths, not that all deployments or platforms are qualified.

The retained independent `native-probe.mjs` was run on macOS against the
merged Native candidate and official client: 100/100 full draft patch/read
pairs, error checks and injected loss/readback passed. Patch p50/p95/p99 was
0.144/0.349/0.491 ms; read was 0.102/0.317/0.447 ms. The final scene and
fault-file SHA-256 matched the Windows values above. This local run qualifies
the reproduction script on macOS; the later Windows retest is recorded below.

## Windows retest of verification changes

The coordinator relayed the following HIMEKO retest; it is not a local run and
the original report was not independently inspected here. The reported result
SHA-256 is `3a13c4908b17346223c99956164c0ae4a4de75419300f332a26f53c4da55944b`.
The worker did not have commit `9916423ec7082dbc1bcedf0384e341e9831f3c9c`;
five verification files were transferred by content and SHA-256. Eight input
files were checked against both the `a127f7c4fc8d599359de903e393e34b6793e5220`
worktree and its Git blobs. The worker reused the same-source 2.11.0.0 SDK,
CLI SHA-256 `3a02ab0c8c290f0929b3e241d73e581a54ebe440752dd86b5791c8cd577dcde4`,
and TS 0.7.0 server SHA-256
`2afb3478e41996d99e5a379db059edb7e29ba3e30714c895c46d24fba9ea0cdf`.

The corrected `test_live_discovery.py` passed 4/4 and `test_contract.py`
passed descriptions and all eight draft cases. The Live stdio probe discovered
22 contract tools and two extensions; preview and transform each returned
`LIVE_TARGET_UNAVAILABLE` for an absent target before dispatch. No real
Windows Live edit was tested. The original CTest result remains 10/11; the
full suite was not rerun.

The retained `native-probe.mjs`, SHA-256
`ac4dde51520fa8fd968bd8b819fd0fe75f160f419390aa6e5ac3a5a648a4ffe3`,
ran with Node 24.18.0 and the official MCP SDK 1.32.3 client. It reported 100
samples each, nearest-rank p50/p95/p99 in milliseconds: patch
0.338/0.426/0.519 and read 0.247/0.320/0.368. Nine tools and three error
boundaries passed. In a separate session the relay forwarded one save and
dropped its actual response; after the 1500 ms timeout -32001, the worker
checked the draft, revision and output without replay. The final scene and
fault-file hashes matched the previous Windows report. This probe contains no
TS file rollback and does not supersede the Windows TS failures.

The previous worker probe, SHA-256
`5ed08eb5f0b94d4b6655b5025a98017d1ae45e1d7febb08130fab1f979d7c82a`,
selected the two candidates with argument 1 or 2 and measured 100 sequential
patch/read pairs in one resident session. Its `performance.now` interval ran
from request construction through successful `callTool` and JSON parsing;
it excluded cloning, deep comparison, handshake, open, save and the fault
drill. Percentiles used `ceil(n*p)-1`, rounded to three decimal places. The new
probe starts its timer immediately before the tool call and ends after parsing
the result, with cloning and deep equality outside the timed region. These are
separate samples, not interchangeable platform performance guarantees.

The independent TS package's README requires POSIX operations; Windows handle
protection is compiled into the private CLI target, not provided by the TS
package. Supporting secure TS files on Windows requires a separate platform
bridge, package delivery and post-publication unknown-write regression work.
The 0.6.6 and 0.7.0 Windows TS file and fallback failures and W11 failures remain;
Linux remains untested. Neither platform is approved for switching the default.
W14 must make a separate platform-specific decision.
