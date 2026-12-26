# Windows x64 W14 candidate and independent AXMB round trip

## Scope

The remote integration tip at both checks was
`74a4046cd1e7a1335d76b49947268edbfa303793`. It is an ancestor of
`d30fa233cece6d157f441ecb0d75ada200648ead`. A local fast-forward-only
merge of the tip into that branch reported already up to date. The tested
clean tree is `ea68c1aaa72afcaf0874f887a0b88ded47186a31`. The Native SDK,
CLI, MCP and W5 installs below all came from that revision. The independent
probe was staged separately, executed and checked byte for byte before
adding it to verification. It does not change the production inputs.

Windows 10 build 19045, AMD64, NTFS, CPython 3.12.10, Node 24.18.0,
npm 11.16.0, MSVC 14.51.36231 and Windows SDK 10.0.26100.0 were used.
The pinned core Git objects and prebuilt Semantic and Skia packages
were read from local caches. The setup step warmed an isolated npm cache
from the public registry, checking the 100 external lock entries and
archive digests. Builds and consumer installs then ran offline.
The two local W5 installs used 96 locked external runtime packages each.
The protocol client was `@modelcontextprotocol/sdk` 1.32.3.

**The Windows aggregate still exits 1.** The historical POSIX check in
`windows-verify.py` reports no `fcntl`, directory flags, `getuid` or
required `dir_fd` support. The updated Windows directory helper now
identifies the empty test directory successfully. The separate Windows
host entry passed. The original 2.10.0.0 host remains blocked. No
publication, default switch, production UI, power-loss, POSIX retest
or full platform qualification is implied.

## Build and package identity

All digests below are SHA-256 of this run's bytes. Verify the installation
against its own trusted inputs before use. New builds and AXMB exports
can have different identities.

| Artifact | SHA-256 |
| --- | --- |
| Native SDK manifest, 22 files | `64b9e899b0dd1b171ca0dda9ba2b524c5ae881e3642f547183b878fb0a632450` |
| Native DLL | `136a9dfcbd9da29d6cc4d303d5f413a4354cdd67ebae70353bbab856b81d69ae` |
| CLI | `db41922d7f1674311ff73f7ee11a8c49555b3ec087229de36ce4f4109eb72337` |
| ICU data | `9f48c7f9c7c94d516a14870707e910ab94d75ae640ff6842c4af53276cd26ebe` |
| MCP archive, 35,602 bytes | `85a57594ec102fac579c29cb9fd2b0ea135831fcc99933a763f837d4807762aa` |
| Matching 2.11.0 Scene facade, 103,748 bytes | `1a9f15cc68c1eb4505b087e347be22088fd00ff32981574eba931aec33160bf0` |
| Scene consumer manifest, 216 bytes | `66834eb48212e9e5237968ac2827d87420edd182e77de9c098fa31e56f952d36` |
| Scene consumer lock, 36,186 bytes | `56635e050a5da7a26133ac1864b767598730aa1de78372142bbb019400429c97` |
| Windows helper in MCP dist | `66ec5a2744da6a03c7193786edb4610958c6e701922ae24023e4309207fbd7a5` |
| Windows W5 archive, 85 manifest entries | `93705cde3fd7c28149f5c4d8ed20648252c4901e4bf9b4589bbbe4d1e70f8661` |
| Adapted historical W5 archive, 83 entries | `859284e7efbd24dd95e015e9a2476d8f71156e7c9c95fc1cecb8a8a20afb4acb` |
| Windows Scene results | `0ed3547a2af9e0f1175d3978ae3892065300c4ef8cfd636aa8a7ee37805fc320` |
| Windows W5 results | `e51f4a35ba34d7fc9cc8505e591bc38429132aa32bc93a5858bcece73ff5bf88` |

The release packer produced `@mostorm/axiom-mcp@0.7.1`. Its metadata
requires Node >=22.14, `@mostorm/axiom` ^2.11.0, protocol SDK 1.32.3,
`ws` 8.23.4 and `zod` 4.6.7. Windows Scene file mode needs trusted
64-bit CPython 3.12+ on an absolute PATH entry. The Windows W5 host
requires CPython 3.12.10+ and a matching local Native install.
Relative to `58a7952817f2424d7d0bce43c34f50fe381a9fe6`, only
`dist/windows_files.py` changed among 24 MCP members. The 31-member
facade archive and consumer manifest were unchanged. Only MCP integrity
changed in the consumer lock. This facade covers the Scene path without
WASM. The unchanged version string cannot authorize overwriting a
published npm artifact. Registry publication state was not checked.

## Results by path

* The five packaging unit tests passed. Native C and ctypes read the
  expected loaded DLL, SDK 2.11.0.0, API 1, Build 0 and clean revision.
  The installed host exported PNG. CLI CTest passed 11/11.
* The installed MCP bin and file boundary probes passed. W11 CLI and
  both MCP adapters passed descriptions, draft round trip, stale revision,
  duplicate output and invalid JSON. Injected post-publication cleanup
  failure reported unknown and preserved the file.
* W13 recorded 100 patch and 100 read samples each for Native and TS.
  The two final Scene hashes agreed at
  `6a68c60ada80c2dc2475995e8763d206d2aee7e208705bb5aa671b1a5f9c8201`.
  Stale, malformed and existing-output checks passed. The separate
  Native probe discovered nine tools and completed another 100 rounds.
* Both W14 TS sessions passed `open_board`, `query_board`, revision and
  unchanged-byte checks. Original input was
  `e5c43f767d75cfdf2f984d55d75b26470aaadcb0b40915ba810e043bcba15ea6`.
  In the independent lost-response case the relay forwarded one save
  and dropped the actual response. On timeout -32001 the draft, revision,
  input and publication were read back. The writer and relay exited,
  zero writers remained, and a new TS session with no output grant read
  `a1f3e54d4f86516db1ad3f5be22ae2dc71026544b6733c14b6d96332e8218e53`.
  No write was replayed.
* W5 returned 0. Eight filesystem and seven owner tests passed without
  skips, including exclusive lock rejection and recovery of one lost
  managed replacement receipt after the writer exited. Pending remained
  blocked. A new AXMB was drawn, saved, rendered, closed, reopened with
  identical first PNG, edited and saved separately. Duplicate output was
  rejected and the source and sentinel were unchanged.
* The unmodified historical worker and directory identify each returned
  1 on a fresh empty directory with missing `fcntl` and
  `PROJECT_FILE_IO_FAILED`. The explicitly adapted
  `e9c8bfa4af681ff7f34978ee4f5573715bd18e85` host used its own clean
  2.10.0.0 Native SDK and the pinned current Windows adapter. The small
  and resource-bearing compatibility exercises passed with counts
  0 → 1 → 2 → 3 and 2 → 3 → 4 → 5, managed versions 5/8/11 and 7/10/13.
  These results leave original Windows upgrade and rollback open.

## Independent application check

All producer processes had exited. The verifier opened an existing
lock with read-only access and zero sharing, confirmed a clean checkpoint
and checked the current host's export against the three-phase receipt and
pinned W6 fixture. The client received a fresh, verified copy. A separate
Python shell and C executable used the installed Native C ABI for state,
edits, resources, snapshots and raster output. Its Windows file operations
use a byte-verified copy of the installed MCP package's standard-library
handle primitives. It did not load the W5 worker or JS controller, call
MCP tools for editing, acquire a W5 lease or use a Scene draft.

The editor translated the existing rectangle from (90, 40) to (102, 40).
Revision advanced from 11 to 12. All four object IDs were preserved and
other objects were unchanged. The editor saved AXMB and PNG under new
names, rejected duplicate publication and exited. A fresh installed
W5 host then used a read-only gateway grant to compare object IDs, kinds,
transforms, three resource identities, revisions, lengths and hashes,
and the PNG. The underlying resource bytes had been checked against their
hashes. The original export, input copy, W6 fixture and producer checkpoint
remained unchanged. This is an independent SDK test application. No
third-party product or OS-enforced source/network isolation was tested.

| Same-run evidence | SHA-256 |
| --- | --- |
| C driver | `307a03a5c41da02030f96d568ded583f3560cdfb463218572ffd0fd0b6a751c0` |
| Current host AXMB | `f29904c384769ff02ec3e80a0b5cacb15c6777e37e37c41293eb68fb09e987cc` |
| Editor AXMB | `4c0cfc6043c5963646142070928e9acd4346a64996bd3ec94fe83a92e49d478f` |
| PNG before | `02bdf0a35bb6a22ffd841f4ef019523e1de5f16ef55df12f984860a03e87bebd` |
| PNG after and reopened | `1af7ead25b17d1510a34e0299a24937d4a57d6708aeabea232de3293979f659f` |
| Input proof | `960c7b1e1179a4027aaa1f50008fed39af6f6375d76123dbd05f79d6059118cb` |
| Independent editor report | `39e4345c35b40e316ffa19e20bedbe7ffd93fc418f72ed12449374995ff79d0f` |
| Reopen report | `bfbc607183703769c4fd05f0dccbefeae88888169771ce2384d7cfa855c03916` |

## Reproduction

Use the [Windows build and Scene setup](README.md#windows-x64-verification)
and the [W5 install instructions](WINDOWS-W5.md), including the separate
historical adaptation. Run from a clean, pinned candidate in an MSVC x64
shell with the locked dependencies and a private, warmed npm cache.
All output paths must be new. The independent probe may be kept in a
separate verification directory. To replay this exact build, use the
tested commit for builds and set `$Probe` to the directory containing
the additional verification-only scripts. On a later checkout build all
candidate components at the same revision and supply that full SHA.
Keep each invocation separate and record its exit. Inspect any unexpected
failure before starting a dependent step.

```powershell
$Revision = git rev-parse HEAD
$V = 'verification/w14-install'
$Probe = $V
python -B -m unittest tools.release.tests.test_headless_verify tools.release.tests.test_mcp_package
python -B "$V/windows-verify.py" --revision $Revision --sdk $SDK --output "$Work/scene" --offline
$SceneExit = $LASTEXITCODE
python -I -B -S -X utf8 "$V/windows-w5.py" --revision $Revision `
  --consumer "$Work/current/npm" --sdk $SDK --old-sdk $OldSDK `
  --old-consumer "$Work/historical/npm" --output "$Work/proof"
$W5Exit = $LASTEXITCODE
```

Inspect the individual results and both original exit codes. Only after
the current package identities and the complete W5 producer checks have
passed, and all writers have stopped, run the independent probe. It
compiles the driver with the installed headers and import library,
checks the loaded app-local DLL and ICU, and preserves each receipt.
The independent result does not replace the aggregate outcome.

```powershell
python -I -B -S -X utf8 "$Probe/windows-independent.py" --revision $Revision `
  --consumer "$Work/current/npm" --scene "$Work/scene" --proof "$Work/proof" `
  --output "$Work/independent"
$IndependentExit = $LASTEXITCODE
```

Use only these synthetic fixtures. An unknown result requires stopping
the writer and inspecting the retained directory. Do not replay a save,
reuse a previous output directory or remove a recovery marker.
