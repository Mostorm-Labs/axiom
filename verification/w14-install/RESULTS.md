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

## Same-source local candidates and version round trips

The product candidate was committed locally as
`099372fee96a421a025acc50fbe95712770a3edb`, parent
`4c915dfb8bcfa35e7c1ea7f065d684742c42032e`, tree
`f2c964a5f3d7301da60279b6e054da6c4a14332a`. The integration branch was
rechecked at the same parent; its local merge with the product candidate is
the candidate itself. No push or publication was performed. The later
verification-only changes in this directory do not change the tested product
source. Recheck the remote and repeat affected tests if integration advances.

On 2026-12-27, clean macOS arm64 candidates were built from the exact product
commit. The Native SDK and CLI package report 2.11.0.0, Build 0,
`dirty:false`, NOT_QUALIFIED. All 23 Native manifest hashes matched, and
`readBuildInfo()` from the installed Runtime returned the exact source
revision. The CLI ZIP passed strict ad hoc signature verification and the
existing offline command, error, no-overwrite and PNG checks. The matching Web
SDK archive was independently extracted with the release verifier; all 48
installed npm files matched its manifest, with root-only SDK exports. The
matching MCP npm package reports 0.7.0. The local host tarball reports its
source and dirty state and its 82 installed files matched its manifest.

| Local candidate | SHA-256 |
| --- | --- |
| Native manifest | `b9871d38f9ad31c0ff4ad339cb6857624431080e1f6a2fa1b1f9f1a8dcb0a954` |
| Native CLI | `d586ac567b5dadf275a63951294c6459095be83782ccfd4a5e24118cb888ef36` |
| Native CLI ZIP | `0099d256eec91fe5ae9ad121b09c02bbb7ba00e5ca596c4caff573e783fea8b0` |
| Web SDK ZIP | `8cf8b67b9dc7b9d48e912bcdee9be6fc5793b38c10a030b3764210143727add4` |
| Web SDK npm tarball | `a8e2529338299b3823d10f76030bf7303e0ba41cbd42632eb6da40e29a4c783c` |
| Web WASM | `a1ff560230c185e06ad2a8f4e156f12bffdad8adaede511e73f28c66cf95677f` |
| MCP 0.7.0 npm tarball | `81abc8b953e354f61e34b6fd152987582364087c19403f94b2bb2231895d693d` |
| Local W5 host npm tarball | `7d37398b1fe7f5bd10b82c303e73970482e246b4bbd87aabb1fb1b340a2bdbcf` |

The old candidate was independently built from clean
`e9c8bfa4af681ff7f34978ee4f5573715bd18e85`, tree
`32d2389838780443c256b6cee590de28a265bd75`, with the same accepted Semantic
and Skia locks. Native 2.10.0.0's 23 files, strict ad hoc signatures, CLI
offline checks and Runtime `readBuildInfo()` passed; the installed 2.10.0 Web
SDK's 48 files matched its verified archive. The old MCP package is 0.6.0.
The W5 host was locally repackaged from this old source with W14's staging
mechanism and a `0.0.0` local package label: this is a real old-source
installation, but is not a claim that such a package was previously published.
The first old Native build failed before configuration because the isolated
HOME lacked the Semantic Store. A private copy of the accepted Store packages
then resolved offline, and the separate second build passed without network.

| Old-source local candidate | SHA-256 |
| --- | --- |
| Native manifest | `b3c3b164630fb5c04e74f192b1dffe8d512775db2adca5ecd6e2f1a354496181` |
| Native CLI | `87c3d3f85e7ec5cfda35bb9d9dc3488f945b5032d891ffb6d075d1df05ced2eb` |
| Native CLI ZIP | `866a920bb61fdde0d796e49a5a7493fbeb088085558634de45fa9d23568b5b54` |
| Web SDK ZIP | `1799a82b4d95d54ed67dd42c75f3da079c8f324dd7f21d87e78af8fe41897500` |
| Web SDK npm tarball | `a99d44d2d070bd851e2b917afbf52788e1b91934509a1a7a723985f9d96e561e` |
| Web WASM | `0848ba718052775ea4558241452da3ccb1211d33f3741e052c106e5c1ad7528f` |
| MCP 0.6.0 npm tarball | `354c5248adf69d848821996deb670448ad77584083c04489e036988758b843a2` |
| Local old-source W5 host tarball | `9681f0a76c942fcb82c01bd21fd573f3be35e0fc352fa4f2eadc79c2897ee1a3` |

The initial npm resolution used exact direct dependencies but two transitives
were newer than the repository lock. That result is not presented as a locked
dependency install. A first attempt to seed the repository lock offline failed
because the private npm cache lacked an exact tarball; it was fetched into the
task-local cache. `make-consumer-lock.py` then seeded old and new host and TS
consumers from their respective source locks and local tarball integrities.
All four performed a fresh `npm ci --offline`; the 96 non-development
dependencies matched their source lock's versions, URLs and integrities. Host
manifests and both SDK manifests matched again, and the tests below were rerun
against those locked installations. A deliberately wrong source revision was
rejected before an output directory was created. `npm ci` validates package
integrity; the package manifests do not independently inventory every npm
dependency file after installation.

With repository file-data reads denied outside the disposable candidate and
installed package paths, an official MCP client exercised the current installed
W5 host and Native CLI. The host created an AXMB project, edited it through the
Gateway, verified the PNG changed, saved a managed version, published a
no-replace `.axiom`, stopped, and opened and edited it in a second process.
The source and sentinel were unchanged. The extracted Native CLI separately
passed its Scene draft file and PNG checks. Installed 0.7.0 TS and Native each
passed 100 draft patch/read rounds, stale and duplicate-output checks and an
injected dropped-save-response drill; the saved file and live draft were read
back before stopping Native and explicitly reopening in TS, without replay.
Those calls are Scene-draft checks; they do not execute Web WASM or prove Live
or AXMB persistence. A separate installed-TS Live bridge assertion uses a mock
Controller and is not a real Live result.

For a resource-bearing AXMB fixture, an old-source installed W5 owner edited and
saved a synthetic project, stopped, the new owner reopened the **same** private
managed store and saved a second edit, then the old owner reopened and saved a
third edit. Object counts advanced 2→3→4→5 and saved versions 7→10→13;
fresh grants, targets and bases were used after each restart. The original,
both earlier exports and a sentinel remained unchanged. This run included the
authorized CJK font resource but preceded the corrected npm transitive locks.
The same old/new/old drill was repeated with the locked installations and a
small AXMB fixture generated by the old 2.10.0.0 Runtime: object counts
0→1→2→3, saved versions 5→8→11, original and earlier files and sentinel
preserved. Separately, locked installed TS 0.6.0→0.7.0→0.6.0 opened, edited
and saved three distinct `.axiom.json` drafts, preserving the source and
sentinel. None of these results demonstrates power-loss durability.

The independent installed Web SDK browser consumer is **not yet passed**. Its
first run used a fresh profile, private HOME and the repository-data denial
sandbox; Chrome's DevTools endpoint appeared, but no output file or diagnostic
was produced before the driver waited indefinitely. After confirming the input
hash was unchanged, the task's driver process was terminated. The profile had
no remaining matching process, open files or listening DevTools port. The
cause is not established. The driver now records CDP timeouts, disconnects and
cleanup; it has not been rerun. The original failed profile and log must remain
available until diagnosis, and the retry must retain the source-denial sandbox.
The prepared retry profile additionally denies writes under the user home
outside the task candidate; its repository-read denial, candidate-read allow,
outside-write denial and candidate-write allow controls were checked without
starting a browser.
Consequently no cross-application acceptance, no macOS default switch, and no
complete W14 acceptance is claimed. Windows and Linux limitations above remain.

### Source-denied browser diagnostic retry

The subsequent retry used the corrected bounded CDP and cleanup driver, a
fresh Chrome profile and HOME, the locked installed Web SDK and host, and an
outer macOS sandbox denying repository file data except the disposable
candidate and denying writes in the user home except that candidate. Controls
confirmed both denials and both candidate-path exceptions. Before starting
Chrome, an independent Native read opened the closed synthetic AXMB input,
SHA-256 `3231dec166d958b6e2f9fc4f99073b1ac5a15aca67a17595e0a22cad36b7b940`,
and observed four objects (sticky, image, two shapes), three resource blobs and
three Runtime resources. This is Native preflight, not browser validation.

The loopback server started and Chrome reported a DevTools endpoint, but the
CDP connection closed before `application_ready`. Chrome stderr repeatedly
reported `sandbox initialization failed: Operation not permitted` and GPU and
network subprocess exits, followed by `GPU process isn't usable`; the browser
terminated with SIGTRAP. Crashpad attempts to write in the real user Chrome
directory were denied by the outer sandbox. No browser AXMB or PNG was
published, and the input SHA-256 remained unchanged. The isolated profile had
no matching process, open files or listening DevTools port after exit. The
full diagnostic log SHA-256 was
`3ad3cd6bfc8787828fadc9e757cfd55d5143508f74bb856dad15875e4e39183a`.
This identifies the second attempt's startup failure; it does not prove the same
cause for the first, silent failure. The application did not load, so there
is no independent Web editing, resource preservation or cross-application
acceptance. The tested source-read and user-file isolation was not relaxed.

### Isolation environment investigation

The follow-up did not start another browser. No provisioned offline VM or
independent GUI environment with verified source and user-data denial was
identified on this host. In a controlled child process, the probe in
`isolation-probe.py` verified actual rejection of a source read and an
outside-candidate write, successful candidate reads and writes, and rejection
of a non-loopback connection while a loopback control connected. These checks
calibrate the test profile; they do not establish the isolation of Chrome,
WebKit or their child processes. A restricted outer Seatbelt profile followed
by a new sandbox initialization returned `Operation not permitted` (exit 71),
consistent with the second Chrome failure. A generic `sandbox_check` network
denial cannot by itself distinguish complete network denial from a profile
that allows selected destinations.

A sandboxed WKWebView consumer is a possible investigation, not an established
working environment or browser result. It needs a disposable isolated GUI
account or offline VM that does not expose the real source or user data, a
private nonpersistent WebKit data store, independently verified source-read,
user-write and network denial for the app and every WebKit helper, and only
the installed SDK and synthetic fixture. App Sandbox creates a container in
the account's home, so changing HOME in the current account is not sufficient
evidence. File-URL module loading, WASM and secure-context support also remain
unverified. If any prerequisite fails, stop without editing; do not disable a
browser sandbox or relax the source and user-data protections. The original
fixture and the second Chrome log were rehashed and matched the values above.

### Windows x64 independent worker report

The HIMEKO Windows worker reported these results for the exact product
candidate `099372fee96a421a025acc50fbe95712770a3edb` on Windows 10 build
19045 x64 with MSVC 14.51. The locally built Native SDK 2.11.0.0 remains
NOT_QUALIFIED. Its 22 manifest entries matched, and the independent C version
and headless probes, DLL and ICU checks, and CTest 11/11 passed. SHA-256:

| Worker-reported artifact | SHA-256 |
| --- | --- |
| Native manifest | `fc19d3fc3428eb28f9329aa901c0786589350f7fbd18cee19c1288b6b6281083` |
| CLI | `148ede4396dbbc8d02e4d0ce5630fc00086a3bca4b362e7426888c56162f0de9` |
| DLL | `10bfc56766e547c1dada48e1797ac70571458537a5d785b9d070d1c3cff73af3` |
| ICU | `9f48c7f9c7c94d516a14870707e910ab94d75ae640ff6842c4af53276cd26ebe` |
| Worker report.json | `0559637445ee7039c9c2dda1e2f97efbab1d1d9c92062857ba858251da78f9d6` |

With Node 24.18.0 and official MCP SDK 1.32.3, the worker discovered the nine
Native 0.1.0 tools and passed 100 full Scene-draft write/read and revision
rounds and three error boundaries. Write p50/p95/p99 were
0.283/0.447/0.505 ms; read p50/p95/p99 were 0.196/0.324/0.443 ms. In each
of two independent dropped-response trials the save was forwarded once,
then read back without replay; the file SHA-256 was
`a1f3e54d4f86516db1ad3f5be22ae2dc71026544b6733c14b6d96332e8218e53`.
These are Scene draft results, not AXMB project or Live persistence results.

The TS 0.7.0 source facade `server.js` SHA-256 was
`2afb3478e41996d99e5a379db059edb7e29ba3e30714c895c46d24fba9ea0cdf`.
Eight tools were discovered, but `open_board` and `query_board` returned
`FILE_OPERATION_FAILED` both for the original fixture and for the saved file
after the old writer and forwarder were stopped; CPython 3.12.10 lacks
`os.O_DIRECTORY`. The W5 host lacks `fcntl` on Windows, and `project-files.py`
empty-directory identify returned `PROJECT_FILE_IO_FAILED`. Thus Windows
engineering projects, independent-client round trip, upgrade and rollback,
and Native default selection did not pass. Linux remains unverified.

### macOS independent Native SDK client round trip

The resource-bearing `new.axiom` from the earlier old/new/old W5 drill was
exported by the installed current W5 owner after an MCP edit and managed save;
that owner had stopped before the next process opened a private copy. Its
document ID was `481914a27d4e4ea882028dd146bd0123`, revision 11, SHA-256
`3231dec166d958b6e2f9fc4f99073b1ac5a15aca67a17595e0a22cad36b7b940`.
The independent test client is its own shell and a separate C process, linked
only to the installed SDK public header and framework. It is not the W5 host,
not a product UI, and does not use Scene JSON. It implements AXMB container
handling and W6 no-replace publication itself; semantic editing and snapshot
capture use the SDK's independent Runtime. It does not write a W5 managed
store, acquire a W5 lease, or reuse a W5 revision token.

The isolated client loaded the same-source SDK 2.11.0.0 framework
`129fe78483b4f188462fb80dd6ef3e741029b34a83cfdec7df19b777f5e87d7e`
(manifest `b9871d38f9ad31c0ff4ad339cb6857624431080e1f6a2fa1b1f9f1a8dcb0a954`,
all 23 files previously checked) and its build identity reported clean revision
`099372fee96a421a025acc50fbe95712770a3edb`. The linked C driver SHA-256 was
`f3702da4365a4ec265cd6954499a995eb106d7605967ecbf900311fcb0a0a89d`.
It restored the snapshot and resources, changed the existing rectangle's x
translation 90→102 using the fresh generation, verified the other three
objects unchanged, captured a fresh revision 12 checkpoint and exported PNG.
The AXMB output SHA-256 was
`98bf4cac6676fd15e5c78281bf07d3bbe4d9655c44cf32f565b380d6c66197fc`;
the PNG SHA-256 was
`cba274990c6cf778bcbcfa3c63f570d9da85f617ffb0c8dc165ce481881ad1b9`
and differed from the before image
`c26e1df8cefecfabe5a9469c2fa972f4763135a8cf8e8b6bd891f18674bd3e0a`.
A second publication to the same name was rejected and both files were
subsequently read and hashed; the original stayed unchanged.

After the independent process closed, a fresh installed W5 host opened the
output and exposed it through the official MCP client. The returned document
identity and all four object identities, kinds and transforms matched the
independent client's readback, including the moved shape. The three resource
IDs, types, revisions, lengths and SHA-256 values matched; the W5 bundle
restore verifies and publishes each required resource. Its PNG hash matched
the independent PNG exactly. This is an independent headless Native client
interoperation result, not proof of a separate existing product or Web browser.

The client and its Native driver ran in an OS profile denying user-home
file-data reads outside the candidate, denying user-home writes outside it,
and denying inbound and outbound network. A known source file read failed,
the installed candidate manifest read succeeded, and a loopback connect was
denied with EPERM. The calibrated companion profile actually checked outside
write denial, candidate write allow and non-loopback network denial. The
reopening W5 host used the same source and write rules with loopback allowed
for its Gateway. The client's first attempt failed before editing or publishing
because the test expected the `version` reply under `value`; the source was
read back unchanged and no output existed before correcting the harness. The
first compile also failed for missing macOS sysroot; the second used the
explicit SDK path. These failures are not counted as passing runs.

This passes the bounded macOS independent Native client round trip only. The
prior Chrome failures remain Web-specific gaps; no existing product UI,
Windows project round trip, Linux execution or whole-platform default-entry
qualification is claimed. Recheck the integration baseline and all affected
gates before any default change.

### Delivery coverage and merge boundary

| Delivery | Evidence and scope |
| --- | --- |
| Native SDK and runtime | macOS arm64 2.11.0.0, 23/23 manifest hashes rechecked; Windows worker's x64 22/22 and CTest reported above; both are NOT_QUALIFIED. |
| Native CLI | Same-source macOS CLI and ZIP identity and offline MCP Scene-draft checks above; Windows worker reported its same-source CLI and nine-tool checks above. |
| npm | Same-source Web SDK 2.11.0, MCP 0.7.0 and opt-in W5 host packages installed locally; package and locked dependency evidence and hashes are above. Nothing was published. |
| Checklist and instructions | Native, Web and local-host manifests, release verifier, `tools/release/headless-local.md` and this directory's reproducible verification instructions. These local hashes are not signatures. |
| Verification clients | Installed W5/MCP, version drill, independent Native C ABI client and installed-host reopen checks described above. Prior browser attempts are retained as failures. |

At the latest remote check, `integration/axiom-w10-w24` was still
`4c915dfb8bcfa35e7c1ea7f065d684742c42032e`, an ancestor of the local
candidate. The resulting local merge is therefore the final verification
commit's tree without a merge conflict. The exact final commit and tree are
reported separately to the coordinator after committing this evidence; they
cannot be embedded self-referentially in this file. The tested product files
and SDK artifacts are from `099372fee96a421a025acc50fbe95712770a3edb`;
subsequent commits change only `verification/w14-install`. The successful
independent client and reopen scripts were compared byte-for-byte with their
staged copies. Any later product or exercised-script change, or integration
advance, requires an affected-path rebuild and rerun against the new merged
tree; the current result does not assert that future result.

The baseline-to-candidate diff changes neither `sdk/`, the MCP source and
package entry declarations, nor `packages/axiom-live`. The opt-in local host
uses the existing authorized Gateway and its real MCP calls passed in the
macOS runs. The matching Web package's 48 manifest entries and root exports
were verified, and the Web adapter remains present; the two source-denied
Chrome launches failed before application readiness, so there is no new
browser interoperability pass.

| Platform | Native default decision |
| --- | --- |
| macOS arm64 | Keep existing default: independent Native client passed its bounded round trip, but browser and real product coverage are missing. |
| Windows x64 | Keep existing default: Native draft tests passed, but TS file reads and W5 project host failed; no project round trip or upgrade/rollback. |
| Linux x64 | Keep existing default: accepted full Native/Skia host and real execution remain unverified. |

### Follow-up: installed Native CLI file clients and old repack

The follow-up fetched integration at `6a469d4768b684acfe948f10d226d80a6050b02d`
and verified its local merge with `319a6fee6c56ad601110e7fe639c28971c330657`
was tree `4f51a2b0785b6a25daba84c46c50e8de01ea177d` before the verification
tool fix and this evidence update. The final change is confined to verification
material; the exact executable test script SHA-256 was
`31759fc01dec3381eff2935b4e459fdfe157a2b914dce6d99b6833bf79df652d`.
It now retains its synthetic test directory after failure instead of deleting
possible unknown-outcome files. The three previous file test scripts have the
same assertions; their only difference is the Seatbelt path exceptions. The
follow-up used equivalent explicit exceptions for each installation.

The installed baseline, candidate, and old macOS CLI packages were exercised
separately with the official MCP SDK client. Baseline and candidate executable
SHA-256 were both `d586ac567b5dadf275a63951294c6459095be83782ccfd4a5e24118cb888ef36`,
while their installed framework SHA-256 values were respectively
`548a590415bf990ca2b3f18c45832dbaa48999a9e547bff7cc81b50773a5c975` and
`129fe78483b4f188462fb80dd6ef3e741029b34a83cfdec7df19b777f5e87d7e`.
Their manifests identify 2.11.0.0 and respective source revisions
`4c915dfb8bcfa35e7c1ea7f065d684742c42032e` and
`099372fee96a421a025acc50fbe95712770a3edb`. The old CLI executable was
`87c3d3f85e7ec5cfda35bb9d9dc3488f945b5032d891ffb6d075d1df05ced2eb`,
framework `39f00ea425cd5b4d1ba4616ff803e4b587308adb32e3a6a12b5d24f2dc7fe6e8`,
and manifest identifies 2.10.0.0 at
`e9c8bfa4af681ff7f34978ee4f5573715bd18e85`. Each discovered nine tools and
passed create and duplicate-create rejection, open/query/check-source,
Chinese text and directory, patch and readback, PNG signature, no-overwrite
save-as, output readback, and unchanged source checks. The synthetic fixture
file SHA-256 before and after the runs was
`2606f0cf7109bf428f0166dc41e47367e0d7fdb59f37b58d2e61df06467ee4a4`.
Each installed CLI manifest's 28 file hashes and four symlink targets, and
each corresponding Native manifest's 23 file hashes, were rechecked.
For each run the JSON-serialized source, saved draft, and PNG hashes were
respectively `45724e311ea073c4f2f3977e903302402c1cffb070f375a791ab3c6bd51e4a13`,
`96a1943f0a2946d817e8e5727639a833b067e4a89b95f9347dbf6887df34e583`, and
`7ed0581d5e16520b28cb95b9fb508487ac377575fbf84b339626e0a955ee48e6`.
All results are Scene-draft results, not `.axiom` project or Live tests.

Each actual CLI used Seatbelt to deny network and child execution and deny
repository file-data reads except its authorized candidate/CLI paths. Separate
controls for each profile rejected a known source read, allowed its installed
CLI read, and denied a non-loopback connect with EPERM. The socket-control
process omitted the CLI's process-exec restriction because the system Python
launcher needs an additional executable; the actual CLI profile retained the
restriction. Earlier socket-control attempts with that restriction failed
before connecting due to the Python launcher, not because network access passed.

The checked-in `repack-old.py` was then actually run on the clean exact old
checkout using its prior isolated source-profile development dependencies.
It produced 80 verified package files; its manifest matched the historical
old host staging manifest byte for byte. The W13 dependency preparation
adapter was again reconstructed byte-for-byte from its checked-in helper but
was not re-executed; its development npm resolution is not the locked consumer
proof. The existing old and current host and TS consumer locks were each
compared against their respective original source lock: all 96 non-development
entries matched version, URL and integrity with no extra entries, and the old
installed host's 80 manifest files verified. This follow-up did not perform a
new offline npm install or infer dependency integrity from lock comparisons
alone; the earlier `npm ci --offline` results remain separately recorded above.

The second Chrome diagnostic's original log was removed during later external
cleanup. Only the previously recorded failure observations and SHA-256 remain;
the log cannot be reconstructed, and no new Chrome run was made. Both failed
browser attempts and all platform default restrictions above remain unchanged.

For later cleanup, the old `stage-old.py` and `prepare.py` now have exact
checked-in reconstruction paths, and the earlier `lock-seed.py` and
`sandbox-check-probe.py` are superseded by the committed consumer-lock and
isolation helpers. The baseline/candidate/old file-client scripts share the
assertions now rerun above; retain their originals until the coordinator accepts
this evidence. The copied version-drill, upgrade, fixture, W13 relay/comparison
and second browser driver match their committed sources. The first browser
driver and early dirty baseline scripts differ, and unique profiles, test
stores, package metadata, dependency caches, and `tool-bin/node` have not been
proved safely replaceable: retain them and any remaining original evidence.
No original or shared cache was deleted in this follow-up.

### Reproducing the project round trip without the historical export

The historical `3231dec...` project hash above identifies the old export; it
is not a required hash for a new run. In a new isolated directory, the exact
committed W6 synthetic input `axis-web.axiom` was checked against independent
SHA-256 `65e2261dd6565641eaca58964f98724641e6dc97697469e5e1b93ef9fab44a6b`.
The matching old-source and current installed W5 hosts then ran the sequential
old/new/old managed drill with fresh grants. Their object counts were
2→3→4→5 and managed versions 7→10→13; the initial fixture and sentinel were
unchanged and the prior exports were checked. The new-source host's separately
returned save-as receipt was
`a975a085856c7301ffa64a9b0cdea4ff07a9c56413c705afc15200fd350fffbd`;
the input readback matched that same-run producer receipt. The different
historical and fresh file hashes reflect separate timestamped exports, not a
reconstruction of the historical bytes.

An independent installed Runtime inspected the trusted W6 fixture and the
fresh export before the Native editor received it. It verified the document ID,
both original object identities and contents, the two added rectangle identities,
dimensions and transforms, three resource records and their exact content
hashes, and all original embedded blob bytes. The authorized CJK font was also
checked against SHA-256 `2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b`.
The input PNG differed from the original fixture PNG. This source proof was
passed separately to the later reopen verifier; the generated file's own hash
alone was not used as proof of its origin or content.

The independent Native ABI client moved the existing rectangle exactly 12 units,
checked all other objects unchanged, captured revision 12 and saved without
replacement; a repeat publication was rejected. Its fresh output SHA-256 was
`4e03cb57c41c805355b24f504154cb1fd1a0c4ecd923c6b1ac7c93f28bd38014`
and PNG SHA-256 was
`cba274990c6cf778bcbcfa3c63f570d9da85f617ffb0c8dc165ce481881ad1b9`.
After the editor exited, an installed W5 host and official MCP client reopened
it and matched the source proof, all four object identities and transforms,
the three resource records, original and output hashes, and the exported PNG.
The source input PNG SHA-256 was
`c26e1df8cefecfabe5a9469c2fa972f4763135a8cf8e8b6bd891f18674bd3e0a`;
the edit changed it and the reopened PNG matched the edited one.

These processes used private HOME and temporary directories, candidate-only
user-home writes, denied source-file reads, and denied non-loopback networking.
The old installation was readable for the producer, while its source checkout
was denied; explicit controls rejected both source reads and an outside-candidate
write, preserved the canary, and returned EPERM on non-loopback connect. The
editor itself denied all network access. No browser was started and the earlier
browser failures, absent raw log, Windows and Linux limits remain unchanged.
The executable verifier and editor bytes used in this run match the committed
scripts; the results concern an independent headless SDK client, not a product UI.

## Windows x64 rerun with retained probes

On 2026-12-27 (UTC+8), the [Windows entry](README.md#windows-x64-verification)
returned **1**. The Native Scene and SDK checks passed. Both TS file
scenarios failed and W5 was blocked. Keep the current default.

The local fast-forward from integration
`74a4046cd1e7a1335d76b49947268edbfa303793` produced the clean tested
commit `f4016957d792078d87e4330e38eeb2c502ab8eaa`, tree
`af6b191738179e9f17ccabcc41173dc4bd331518`. It includes the original
`099372fee96a421a025acc50fbe95712770a3edb`. The only differences since that
candidate are under `verification/w14-install`. The W13 tree is
`9a1e9d8981789501177d8e6e1b61cf2ea7c1cb2f`. The SDK embeds the tested
commit, excluding the subsequent documentation of this run.

Windows 10 19045 x64, MSVC 14.51.36231, Windows SDK 10.0.26100.0, CMake
4.3.3, Ninja 1.13.2, Node 24.18.0, npm 11.16.0 and CPython 3.12.10.
The core inputs matched their pinned Git blobs. Semantic v2 resolved
offline from a private Store copy. The shared full Skia Windows D3D12
release verified offline in place. After warming a private npm cache, the
SDK build and verification commands in the README ran with `--offline`
using new outputs. TS 0.7.0 used the source facade without WASM, with 100
external lock entries checked, including the official MCP SDK 1.32.3.

| Measured file | SHA-256 |
| --- | --- |
| windows-verify.py | `fe5164a07c5c7791e7ab5a4ae989913bd01a407a10419370ff05150af579d077` |
| windows-version.c | `c8fb98a1df14f822aae02fbd031e6088a30ab3e280594b737eb2699528aab9ad` |
| windows-mcp.mjs | `fa6ffde4c1c9db3045993452c2199888e6ca4b3a98a6d33795405f49f9793990` |
| native-manifest.json | `f67876988ae5713936ee4a9d864d798468a2d91308ba1f9f74aadf9012359609` |
| axiom.exe | `950e26c0fec0753fe9ce7b8210167d91132dcab6b1c159ee9e211f0685d322fd` |
| axiom.dll | `4303882ea02a8ddc558eb7ac6faf4238bd902f6421a86599fc33ddb0459d0bc7` |
| icudtl.dat | `9f48c7f9c7c94d516a14870707e910ab94d75ae640ff6842c4af53276cd26ebe` |
| dist/server.js | `2afb3478e41996d99e5a379db059edb7e29ba3e30714c895c46d24fba9ea0cdf` |
| dist/files.py | `a934e9dbdb72906f4d20ed74c02db9a0138df2e9f9d807eafad9da536f54335c` |
| results.json (this run only) | `5b87bf15c058d613659576abdf5a81ff906adacac6fecc29e1b7d63c417af7d8` |

All 22 Native manifest hashes and the complete 19-file CLI installation
matched. C and ctypes loaded the expected DLL and returned identical
`version` JSON with API 1, platform `windows`, Native SDK 2.11.0.0, Build 0,
the tested source revision and dirty=false. The SDK remains
`NOT_QUALIFIED`. Both consumers had empty stderr. The repository headless C
test passed. CTest passed 11/11. The installed CLI imported `axiom.dll`
and the MSVC runtime. The additional system-PATH CLI checks validated and
queried all four fixture objects and rendered a 220 × 160 shape PNG
(`694b41591ca5e33dcd602294ab3937b99dcad6abb36c46c186dbd2ec8b78daee`).
Negative controls rejected a different expected revision, a disposable SDK
copy with a byte appended to its ICU file, and an existing output directory.

| Official client scenario | Exit | Observation |
| --- | ---: | --- |
| W13 Native 0.1.0 | 0 | Nine tools, 100 complete patch/read pairs, matching scenes and revisions, STALE, INVALID_ARGUMENTS and OUTPUT_EXISTS, independent lost-response readback |
| TS original | 1 | Eight tools, open_board and query_board both returned FILE_OPERATION_FAILED |
| TS after Native exit | 1 | Native readback and exit checks passed, then eight TS tools and the same two file errors |

Resident nearest-rank p50/p95/p99 in ms were 0.333/0.448/0.532 for
`patch_board` and 0.233/0.312/0.406 for `query_draft` (100 samples each).
In each of two fresh directories the relay forwarded one save and dropped
the actual response. The second drill observed timeout -32001, verified
the complete live draft and revision and checked the unchanged source
(`e5c43f767d75cfdf2f984d55d75b26470aaadcb0b40915ba810e043bcba15ea6`).
The saved Scene matched in full and its SHA-256 in both drills was
`a1f3e54d4f86516db1ad3f5be22ae2dc71026544b6733c14b6d96332e8218e53`.
The monitored writer loaded the installed DLL. Its PID and the relay PID
had exited and zero matching writers remained before the new TS session.
No save was replayed. Both TS sessions left input bytes and directory
entries unchanged.

Each TS process used the verified private Python launcher. Both direct
helper reads exited 1 with `FILE_OPERATION_FAILED`. In both cases a separate
read-only trace observed `AttributeError` at `dist/files.py` line 23 on
`os.O_DIRECTORY`. The W5 `fcntl` import and empty-directory identify both
exited 1, the latter reporting `PROJECT_FILE_IO_FAILED`. The required POSIX
flags and directory-relative operations were unavailable. The W5 path
stopped before opening any store. This run establishes no Windows AXMB
round trip, W5 installation, product interaction, upgrade, rollback, Live
persistence, crash recovery or release qualification.
