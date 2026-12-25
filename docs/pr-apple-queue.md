# Reviewed PR Apple validation

The default is GitHub-hosted macos-15. Forks, other authors, other operators and unreviewed revisions stay there. No PR job has Actions write access. The existing classifier decides whether to request iOS ARM64, its ARM64 simulator and GT-G0-13. Preserve the macos-arm64 call and required macos gate entry when integrating the separate scoped classifier. The desktop lane is dormant until that classifier selects it.

## Activation and trust

This draft would replace the registration-only controller on main. Keep both
variables unset until a separate protected-main review and infrastructure approval.
A branch copy cannot receive workflow_run requests. Never add the release runner
490 or any shared machine account to this pool. Do not change Default.

1. An administrator must create the dedicated organization runner group
   `axiom-pr-isolated`, allow only this repository and only the directly defined
   worker at `Mostorm-Labs/axiom/.github/workflows/pr-apple-local.yml@refs/heads/main`.
   Verify a branch copy cannot schedule there. Protect main, workflow changes,
   variable administration and Actions write access. If selected-workflow
   restriction is unavailable, leave routing off.
2. Provision a fresh macOS 15 ARM64 guest per job on idle hardware, using a
   trusted external launcher and one-job JIT registration as `axiom-pr-vm-01`.
   Serialize guests with this name. Destroy the disk on every exit, including
   cancellation. Keep registration credentials outside the guest. No host mounts,
   clipboard, keychain, release credentials, shared caches, signing or host sockets.
   Enforce outbound policy outside the VM: deny host, LAN, metadata and private
   IPv4/IPv6 destinations including DNS rebinding, allow only required public
   GitHub and locked dependency endpoints. Verify denied routes before enrollment.
   A runner label, temporary HOME or process sandbox alone cannot enforce this.
3. Prepare Xcode with iOS SDK and simulator SDK, Python 3.12 in a writable guest
   environment, CMake, Ninja, Git and Node 22 and 24.18.0 under
   `/opt/axiom/node22/bin` and `/opt/axiom/node24/bin`. Validate capacity first.
   Registration IDs change between guests. Check group and name, reject 490
   and any ID change during a job. Only after validation set AXIOM_APPLE_POOL
   to `isolated-v1`. Clear the pool and review variables to disable new requests,
   drain existing work and destroy guests. Never redirect pending jobs to Default.

After reviewing all code, scripts and dependencies, a trusted administrator records the two full lowercase commit IDs as repository Actions variable AXIOM_APPLE_REVIEW in the form BASE_SHA:HEAD_SHA. This is a public approval, never a secret. Open the reviewed same-repository PR as luckievan or generate a fresh PR event as that operator. Do not rerun a reviewed attempt. Clear the approval after completion. Changes to either revision invalidate approval. The controller validates the PR path, author, triggering actor, repository, base, head, current synthetic merge and both ordered parents. The worker checks them again before fetching reviewed code. Only trusted main code receives a controller token. No PR artifacts or caches are loaded by the controller.

Each role has a separate Ubuntu controller and isolated read-only child run. The 300 seconds begin at local job creation. Assignment or execution evidence permanently prevents fallback. After a confirmed unassigned cancellation the read-only PR observer calls the existing hosted workflow for the same merge. Any ambiguity, timeout, real failure or missing result blocks the required check. Initial GET visibility failures retry at most six times. Dispatch and cancellation are never retried. Only one route may succeed. Local evidence is checked on disk and removed, with no SDK delivery, signing or artifact transfer. Existing hosted evidence rules remain unchanged.

## Validation

Run Python unittest discovery under tools/ci and Node tests in .github/routing. For a trusted drill record the parent run, merge, controller job, child creation, assignment or cancellation, runner ID, execution time and pr-gate outcome. Verify an idle guest accepts work and a naturally busy pool leaves another role queued for at least 300 seconds. Do not occupy or interrupt the machine. For a negative drill use a reviewed failing assertion and confirm no hosted substitute runs. A successful hosted-only PR does not establish a local hit or timed handoff.
