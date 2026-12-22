# Local SDK release builds

Dispatch **Axiom SDK and demo release** with all defaults for a full verification without publication. The workflow SHA and positive parent run number identify all packages. Use a fresh run for every new compilation. For a standalone RN dispatch, select the exact workflow revision and pass its matching ref or SHA. Standalone builds use Build 0.

| Machine | Work |
| --- | --- |
| mac-ci-arm64-02 (490) | Identity, Web and Chrome, Apple device and simulator, Android arm64 and x86_64, RN packaging and release checks |
| windows-ci-02 (463) | Windows SDK, Demo, 33 service tests, Session 1 test and both external consumers |
| windows-ci-01 (464) | Noninteractive Windows x64 native build and RN Windows package |

Keep the ordinary desktop user logged into Session 1 on 02. Each verification uses a unique passwordless limited task with no triggers. Its scheduler limit is 22 minutes. The controller waits at most 23 minutes and removes the task and handoff. Inspect the identified directory and task after an interrupted machine shutdown.

## Scope and trust

Only the configured operator (AXIOM_LOCAL_ACTOR, default luckievan) can request local release builds in this private repository. Review the selected SHA before dispatching. Release tags must point to current main and match the logical version. Only tag push or explicit publication on that tag can publish the complete SDK. Web preview publication remains a separate explicit main dispatch. Keep organization runner and workflow write access restricted. An author able to edit the workflow can also edit its conditions.

PRs from the same trusted operator into main use 490 and 463 for the Web and Windows checks. Other PRs use GitHub-hosted workers. PRs never use 464 or release handoff. Local jobs queue when machines are unavailable. There is no hosted selector, Actions write permission, hosted build fallback, or Actions artifact/cache dependency for the release path. GitHub Actions orchestration, private checkout, existing locked SDK releases, tool downloads and the configured registries still require connectivity.

## Delivery

Each producing machine keeps checked files under a unique delivery directory in its Axiom workspace. The jobs exchange only run-bound receipts, public certificates and checksums through GitHub job outputs. The temporary HTTPS receiver on 490 listens only on private addresses for up to ten minutes. Both Windows clients must reach the same Mac via the LAN. No firewall changes or persistent services are required. Certificates are pinned for each side. Only three fixed Windows outputs can be sent. A missing file, different digest or mismatched identity fails verification.

The Mac checks all nine ZIPs and five RN tarballs and generates the shared release record and checksums. A dry run removes the temporary delivery directories on all three machines. For publication, only the Mac retains the verified files by run ID to support publication-only retries. Each publication job checks its copy against the successful verification output. Remove the specific retained directory when publication and its retry window are complete. Interrupted runs may need per-run cleanup. GitHub Release creation, npm and notifications remain separate from read-only builds.
