# Mac CI rehearsal (110)

This draft PR exercises the Apple Build 0 checks on mac-ci-arm64-03-Gin
(ID 666, Default group 1, label `axiom-check-666`) only. There is no fallback.
The job requires 12 GiB free, all three Apple SDKs and native CPython 3.12.
Sandboxed Git commands use the Apple-signed Git in the selected Xcode installation.
The maintainer requests one run by changing the PR title to
`Mac CI rehearsal 110 @ <full head SHA>` after inspecting the diff and live merge.
The job checks the current base, head, merge and assignment before checkout.
Only the rehearsal workflow and this note may differ from the pinned main tree.

The evidence describes unsigned verification builds and logical Apple adapter
checks. It does not qualify physical devices or authorize publication.
