# Windows W5 local evidence

The current host passed the installed AXMB checks on Windows x64.
**Original Windows rollback remains unqualified.** No default change,
publication, cross-application claim or power-loss guarantee follows.
[Reproduction steps](WINDOWS-W5.md) use the same locked dependency and
consumer paths. Previous W14 Scene results, including failures, still
apply to their recorded revisions.

## Inputs and provenance

The Windows adapter and current Native SDK were built from the clean
commit `0f119a25a10754da2fdb3319542ce1cab26bd3c3`, tree
`e94f42c4550192a23ad5005bc116e47efe4dc2df`, directly above
`58a7952817f2424d7d0bce43c34f50fe381a9fe6`. The subsequent verification
changes do not change the host, adapter, codec, packer or Native SDK.
The historical SDK and host sources were clean at
`e9c8bfa4af681ff7f34978ee4f5573715bd18e85`. The adapted package
identifies both revisions. Both development SDKs are `NOT_QUALIFIED`.

The run used Windows 10 build 19045, AMD64, local NTFS, CPython 3.12.10,
Node 24.18.0, npm 11.16.0, MSVC 14.51.36231, Windows SDK 10.0.26100.0 and
official MCP client 1.32.3. Core sources were checked against the locked
Git objects. Semantic resolver and prebuilt Windows D3D12 Skia validation
used the accepted offline inputs. Both Native builds used
`tools/release/build_native_sdk.py --target windows-x64 --offline`.
The current build used `--skia-install-root`. The historical builder
verified an isolated copy in its own dependency directory.

The local npm cache initially matched 62 of 100 external build packages.
The preparation step downloaded from the public npm registry into a
fresh private cache and verified all 100 lock entries and content digests.
Both clean consumer installs used `npm ci --offline --ignore-scripts`.
Each installed lock matched 96 external runtime entries and one local
host. The runner verified every listed host and SDK file, compared the
archive and installed manifests, and read both matching SDK versions
and clean revisions through the loaded DLL. All hashes below are SHA-256.

| Input | Current 2.11.0.0 | Historical 2.10.0.0 with private adapter |
| --- | --- | --- |
| Host archive | `8b0ac69124163d5736216a016cbfa31b6a30ca04025c9ade4b16f4d39ae8172e` | `e097a4fa1dd8e52f3dd686f7c664aa4cc5d7ded3907a608912de16f40d084fc8` |
| Host manifest | `d942dcd306fc295369a2ce0717bc1e7a58b700b1e750b23c08f0f79e71665e96` (85 files) | `e7e6cb01994f1b20066ef9d20e4707665bdc23be4ee6bdacb30075ae9f5b6137` (83 files) |
| Consumer lock | `dfac0877ce576c2abef48babab1674089033188310c6300842bcf8806d974b0c` | `e46444b4688b243cfab6bff96cb83fb12122dcf96795aed11d5296c7d3c7d12d` |
| Native manifest | `160776db8ececcb9523bef420bcd805249542a60cdf2ff373effa604d9f3e71a` (22 files) | `0f9da9c7afb679a22bed15cc4c6cbb20a9de535b53d50f598c3db3cddbc3938e` (22 files) |
| axiom.dll | `45c5069197c0b325700e5853db5283f4b300bb44a6227c735ffba5ca562ca233` | `274e3e482977d7ef2381dc237cbad78c9015384bbeacd607321e51437a407e79` |

Both app-local ICU copies matched their SDK's
`9f48c7f9c7c94d516a14870707e910ab94d75ae640ff6842c4af53276cd26ebe`.

## Observations

The final `windows-w5.py` run with both installs returned 0. Its
`results.json` digest was
`160682c3f154a9e912d9a930f028a7cec5bca1066763e1122d5d774bd3eb86f2`.
Each independent run uses fresh identities. Compare the bytes and receipts
within one run.

* Eight NTFS tests passed. They covered nonprivate permissions before lock
  creation, hard links, a junction, directory identity changes, aliases,
  size, Unicode filenames, private replacement, no-replace and injected
  flush failures. A failed file flush left no output. A failed directory
  flush after publication returned `PROJECT_PUBLISH_OUTCOME_UNKNOWN` and
  preserved the output.
* Seven owner tests passed without skips. A concurrent worker received
  `OWNER_BUSY`. The managed-save test discarded the result of one actual
  replacement, stopped the worker, then reopened for recovery. The pending
  marker remained, resume was denied, and the bytes, digest and revision
  matched the single publication. No write was replayed. The suite also
  exercised a lost checkpoint receipt, an interrupted Runtime mutation,
  cooperative handoff, image custody across restart and durable revocation.
* The installed service and official loopback client created an empty
  project, drew a rectangle, saved the managed project and exported AXMB
  and PNG. After the first writer exited, a second process opened the file
  in a fresh store. It saw one object and reproduced the first PNG digest
  before adding a second rectangle. The PNG then changed. Both duplicate
  exports were rejected, and the source and sentinel survived.
* The small historical fixture and the pinned W6 Web font fixture each
  passed three sequential processes against one store per fixture.
  The adapted historical, current and adapted historical owners checked
  continuity of managed identity, revision and digest across restarts.
  Object counts advanced 0 → 1 → 2 → 3 and 2 → 3 → 4 → 5. Managed versions
  were 5, 8, 11 and 7, 10, 13 respectively. Each source, prior export and
  sentinel retained its bytes.
* Five local packaging unit tests passed. A separate offline Scene
  installation passed the installed-bin probe, Windows file boundaries
  and W11 post-publication failure test. These checks cover the shared
  helper's existing Scene defaults.

| Final sample | SHA-256 |
| --- | --- |
| First AXMB | `548d550ac759d8d2535d6302b096637b5e467f5753e6c062d126ecdb36348aa9` |
| Reopened and edited AXMB | `233defecf1ada27bf4eb1fe53195c9c4124d7e778ed623ee0357f8319839cd77` |
| First PNG and reopened view | `9af278685fa4916aff14b1d94050b38439b4cd506edf0fc56e75d18338e24278` |
| Edited PNG | `0a4b7e7ac5ebf29342ab46552a2fc65766508619ef4f315c8434b1000860bfb0` |
| Historical empty AXMB | `ad3aa5b3944461b5b6fcf98cdab422a5e67363bb3509f686afee11445e2a4d2a` |
| Adapted return, small fixture | `1e8afadedf143e147a0482ca2f8fda231b3948ebeaf841fd4a90eda0c7e218da` |
| W6 input | `65e2261dd6565641eaca58964f98724641e6dc97697469e5e1b93ef9fab44a6b` |
| Adapted return, W6 fixture | `9ffd089e4ce1b0d0ec71b7efca2b83d91659cbc64c937733792f28878e0097a3` |

## Limits

The **unmodified** historical worker exited 1 with
`ModuleNotFoundError: No module named 'fcntl'`. Its project helper
exited 1 with `PROJECT_FILE_IO_FAILED` on a read-only identify of an empty
directory. The original Windows host cannot start, so its upgrade and
rollback path remains blocked. No qualified historical Windows W5 install
was available. The private adapter drill does not establish compatibility
with an unmodified reader. This run did not retest POSIX, another product UI,
a power interruption, a different filesystem or a hostile same-account writer.
No platform default or release gate was changed.
