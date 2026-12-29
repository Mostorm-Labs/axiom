# Mac CI rehearsal (110)

This draft PR exercises the Apple Build 0 checks on mac-ci-arm64-02
(ID 490, Default group 1, label `axiom-delivery-490`) only. There is no fallback.
The job requires 12 GiB free, all three Apple SDKs and native CPython 3.12.
Sandboxed Git commands use the Apple-signed Git in the selected Xcode installation.
The maintainer requests one run by changing the PR title to
`Mac CI rehearsal 110 @ <full head SHA>` after inspecting the diff and live merge.
The job checks the current base, head, merge and assignment before checkout.
Only the rehearsal workflow and this note may differ from the pinned main tree.

The evidence describes unsigned verification builds and logical Apple adapter
checks. It does not qualify physical devices or authorize publication.

## Capacity and retries

Check both the runner workspace and `/private/tmp` with `df -k` before requesting
a run. The job checks each again on arrival and stops below 12,582,912 KiB.
Allow room for other disk activity between dispatch and assignment. In run
52584017280, available space fell by 144,536 KiB over that interval.

Only attempt 1 is eligible. After a capacity failure, verify that the previous
job has ended and that both volumes have recovered before requesting a fresh
run on a reviewed head. A rerun of the failed job cannot produce valid evidence.
