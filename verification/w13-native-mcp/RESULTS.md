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
