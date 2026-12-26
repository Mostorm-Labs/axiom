# W14 preliminary evidence and open gates

These are development results, not W14 completion or a platform default switch.
The baseline and remote integration branch observed on 2026-12-26 were
`4c915dfb8bcfa35e7c1ea7f065d684742c42032e`; its Git tree was
`b9871b5c1975eed0e55311fea05146575fe7370c`. The W13 matrix leaves Windows TS
file and Native-to-TS rollback failing at both 0.6.6 and 0.7.0, while Linux
has neither a full accepted Skia/Native host nor real-host evidence. macOS W13
was scoped to the paths in its results, not complete W14 acceptance.

On macOS arm64, the baseline Native SDK was built offline using the locked
Semantic Store and the verified installed Skia SDK. Its manifest reports
2.11.0.0, revision `4c915dfb8bcfa35e7c1ea7f065d684742c42032e`, dirty=false,
NOT_QUALIFIED; manifest SHA-256 was
`c126e948eb9d03314f4cca5ab2b0a30b1350ac1d6659f7c86c3e3db5f2876946`.
The same-source CLI SHA-256 was
`d586ac567b5dadf275a63951294c6459095be83782ccfd4a5e24118cb888ef36`;
the ad hoc signed ZIP SHA-256 was
`dbe09d06747efbedacc6ffa288fa85a73c06bf16c755b4e808670c0605d96e02`.
The existing fresh-extraction verifier passed strict signatures, denied network
and child execution, CLI Scene commands, no-overwrite checks and a nonblank
320x180 PNG. This is a local unsigned-for-release candidate, not notarization.

The official MCP client also discovered and exercised the extracted Native CLI's
file/draft tools and `render_draft` in a separate sandbox which denied network,
child execution and repository file-data reads except the disposable candidate
directory. The test checked Scene content, Chinese path and text, PNG signature,
no overwrite and unchanged source. It is `.axiom.json` draft evidence only.
An initial attempt to nest the existing sandbox inside a second sandbox failed
with a closed MCP connection; a single profile with the same restrictions and
the source-read denial passed. It is not a successful nested-sandbox result.

The W14 host implementation was then staged as an explicitly **dirty** npm
candidate, using the baseline Native SDK above. It was not a same-revision W14
build. npm installed the candidate and dependencies in an isolated consumer;
all 82 manifest-listed files matched that installation. With a private HOME,
and an OS sandbox denying repository file-data reads outside the candidate and
output subtree, the installed host and official MCP client created a new AXMB
project, imported it into W5's managed owner, discovered and called the live
tools, made a rectangle, verified the PNG changed, saved the managed project,
and published `created.axiom`. A second host and Runtime process reopened that
file, added a second rectangle, verified the PNG changed, and exported
`edited.axiom`. The original project and a separate sentinel stayed unchanged;
duplicate save-as was rejected. For that synthetic run the file hashes were
`95e3432d4c4d6a5a2b5e50599ac1dea8afb85b55c4fb72827c7b31e7ab8b6fa2` and
`b3ffddadc81e6988339d4d64ea980032f1b70333101dbb522508307ea77f8f59`;
the two PNG hashes were
`9af278685fa4916aff14b1d94050b38439b4cd506edf0fc56e75d18338e24278` and
`0a4b7e7ac5ebf29342ab46552a2fc65766508619ef4f315c8434b1000860bfb0`.
The source-denial control rejected reading a known repository file while
allowing the candidate manifest. Two host processes are not an independent
SDK editing application or a product UI.

The first installed-host test correctly published its output but its test
assertion expected a `sha256:` prefix where `saveProjectAs` returns bare hex.
The actual file was read back and its digest matched; a new isolated test then
passed with the corrected assertion. No write was replayed against that output.
The W5 owner suite passed 6/6 with the baseline Runtime, including a deliberately
lost initial checkpoint response: one write, blocked owner, then explicit
inspection and resume of the recorded clean checkpoint. Package inventory
verification's tamper and identity test passed. These tests establish neither
power-loss durability nor automatic rollback.

Still required: a clean same-source W14 Native SDK, CLI, Web SDK and npm package
with all hashes verified; the full installed test on the latest integration
merge; a real independent application or independent public SDK editing client;
and an actual old-to-new-to-old installation and project-preservation exercise.
The older `e9c8bfa4af681ff7f34978ee4f5573715bd18e85` commit exists and reports
2.10.0.0, but no matching Native manifest was found in the locally inspected
temporary SDK directories. Do not mix its artifacts with 2.11.0.0. W5's
`worker.py` imports POSIX `fcntl` and `project-files.py` uses POSIX directory
operations, so W5 cannot currently be claimed as a Windows standalone host.
The baseline TS Windows failure and the Linux SDK gap remain unresolved. No
platform has yet passed the complete W14 gate; existing defaults stay unchanged.
