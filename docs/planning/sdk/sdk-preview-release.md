# Consumer SDK releases

`sdk-preview-release.yml` builds consumer SDKs from one source revision and
`sdk/version.json`. It calls `rn-sdk-release.yml` for the native builds and
passes the shared Build number. ZIPs use the `axiom-sdk-preview-v1` manifest
format and ship on a regular GitHub Release.

Each release ships nine ZIPs.

- `axiom-sdk-windows.zip`: the DLL/import stub, public C/POD and caller-side C++
  headers, CMake consumer config, ICU, licenses and an external example.
- `axiom-demo-windows.zip`: the actual DLL-linked example and runtime assets.
- `axiom-sdk-js.zip`: the public ES module and types, private loader, WASM,
  DOM/IME adapters, licenses, server and Web Demo.
- `axiom-demo-web.zip`: the same JS SDK and Demo with `index.html`.
- `axiom-sdk-ios.zip`: the iOS/iPadOS XCFramework with arm64 device and
  simulator slices.
- `axiom-sdk-macos.zip`: the macOS arm64 framework.
- `axiom-sdk-android-arm64-v8a.zip` and `axiom-sdk-android-x86_64.zip`:
  one NDK shared library per ABI.
- `axiom-font-assets.zip`: optional host-supplied Demo fonts and their licenses.

The standalone native ZIPs reuse the libraries staged for React Native. Each
includes the native C header, matching assets and licenses, and the
[integration guide](../../../sdk/native/standalone-sdk.md).

Consumer packages do not contain Runtime, Semantic or Skia component archives.
Windows callers may use /MD; only versioned POD/opaque handles and owned response
buffers cross the DLL boundary. Source developer components remain opt-in.

Every ZIP's `manifest.json` binds the exact source revision, SDK version, Build
number, and file hashes. `release.json` and `SHA256SUMS` cover all nine ZIPs.
The release verifier checks the complete set against this run's identity
before GitHub publication.
Earlier releases and their historical asset names remain immutable.

Windows verification includes out-of-tree /MD and pure C LoadLibrary/unload/reload callers,
packaged consumers and public identity/background/export regressions. Web
verification includes actual Chrome/WebGL2, real npm packing, outside-checkout
installation, positive/negative TypeScript consumers, and packed identity,
background and image-export APIs plus Demo downloads.

Publication requires a new `v<SDK version>` tag. After the Web, Windows, and
native jobs pass, CI creates a draft, uploads all verified assets, and publishes
it as the latest Release. Pull requests and default manual runs build Web and
Windows for verification. A manual run of `rn-sdk-release.yml` stages the
existing RN npm tarballs as Actions artifacts.

After GitHub publication, `publish-npm` extracts that run's verified Web asset using
`tools/release/npm_publish.py`, checks exact provenance, hashes, paths, required
assets, stable version, namespace and registry policy, then publishes the unchanged
payload as `@mostorm/axiom` to `http://npm.nearhub.cc/` with the `latest` tag. The npm
whitelist retains provenance, loader, WASM, types, Demo and licenses.
In parallel, `publish-rn-npm` uploads the same run's five React Native tarballs
to the same registry with the `latest` tag.

The repository Secret `AXIOM_NPM_TOKEN` supplies `NODE_AUTH_TOKEN` only to the
publication step. setup-node supplies temporary npm configuration. Credentials must
never enter Git, archives, tarballs, Actions artifacts or logs. PR and diagnostic
runs receive no publishing credential. Authentication or upload failure fails the
job; GitHub publication alone does not establish npm success.

Before another release, align `sdk/version.json`, `sdk/web/package.json`, and the
exported version literals in `axiom.mjs` and `axiom.d.mts` to the same unused stable
version. Push the source branch, then the matching version tag. Conflicts fail;
do not overwrite versions. If interrupted publication already reached npm, inspect
its exact identity before recovery instead of republishing over it.

Consumers configure `@mostorm:registry=http://npm.nearhub.cc/` and an environment
credential as shown in `sdk/web/README.md`, then use:

```sh
npm install @mostorm/axiom@0.0.1
```

The regular version does not imply production, Gate or physical-input acceptance.
Physical IME/touch/DPI, recorded legacy failures and the deferred D07 injected-OOM
work remain separate. Applications own persistence, synchronization, resource
storage and durable close. Snapshot does not include resource blobs or Undo history.


## CI routing

`Axiom SDK and demo release` owns product PR verification and immutable tag
publication. Its Windows regression set, Section codec, real DLL/LoadLibrary
consumers, Chrome/WASM consumers, npm packing and archive checks remain mandatory.
The lightweight `CI Boundary Contract` checks this routing on workflow changes.

G4.5 Programmable Brush, GT-G4.6-C and GT-G4.7 are task-specific qualification
workflows. They retain their build/test/evidence steps but run only through
`workflow_dispatch`; shared Runtime, CMake, SDK or release changes do not schedule
those matrices automatically. This routing change neither passes nor cancels any
Gate obligation. A qualification owner requests a fresh run at the intended source
ref when that separate evidence is needed, for example:

```sh
gh workflow run g4-7-qualification.yml --ref <qualification-source-ref>
```

No qualification workflow is a `needs` dependency of SDK publication. Other
semantic, dependency and platform CI retain their own scoped triggers; their
failures must be classified independently rather than being treated as SDK
publication results.

## Apple runner fallback

The macOS arm64, iOS device, iOS simulator, and native packaging jobs normally
use GitHub-hosted `macos-15`. GitHub matches every label in `runs-on` and applies
runner group membership as another requirement. It does not try labels in order.
The release workflow uses a deliberate fresh dispatch because GitHub can mark
allocation failures as job cancellations and there is no typed allocation-failure
result in workflow expressions. The hosted identity job verifies the prior run
through the Actions and Checks APIs. It requires a completed failed first attempt
at the same release tag and revision, an unassigned `macos-15` job with zero
executed steps, and GitHub's failure annotation that no hosted runner acquired
the job. A capacity notice or a cancelled job alone is insufficient. Assigned
jobs, other failures, and cancelled runs disqualify the attempt.

### Enable for a reviewed release tag

1. Have an organization owner verify that GitHub enforces **selected workflow**
   access on the dedicated `axiom-trusted-apple-release` runner group. Restrict
   repository access to `Mostorm-Labs/axiom` and the selected workflow to
   `Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/tags/vX.Y.Z`.
   Protect that tag with an active GitHub ruleset and restrict who can create or
   change it. Review the full source SHA reachable from the tag and its workflow
   inputs before granting access. Verify that a PR or other workflow cannot
   request the group. The repository variable and workflow conditions are
   operational guards. They do not establish the runner access boundary.
2. Verify the approved runner with `bash tools/release/apple_runner_preflight.sh`
   under its service account. Use Apple silicon and full Xcode 16.4 (16F6), the
   toolchain recorded for the locked Apple Skia packages and the hosted release
   image. Apple requires macOS Sequoia 15.3 or later within Xcode 16.4's supported
   OS range. The preflight checks the selected Xcode, first-launch setup, macOS
   and both iOS SDKs, and compiler/signing tools. The existing package job links
   and runs the packed macOS C consumer. The Apple build uses macOS 15.0 and iOS
   17.0 deployment targets.
3. Once the access policy and preflight are verified, set the repository Actions
   variable `AXIOM_APPLE_FALLBACK_REF` to the exact approved `refs/tags/vX.Y.Z`.
   Leave it unset if workflow-scoped runner access or the matching toolchain
   cannot be verified. Keep the personal runner out of the org Default group
   if that group would grant Axiom access.
4. For an unpublished candidate, confirm GitHub and npm publication have never
   occurred. Then request a new run at the existing tag with the failed hosted
   run ID.

   ```sh
   gh workflow run sdk-preview-release.yml --ref vX.Y.Z \
     -f publish_release=true -f apple_fallback_run=FAILED_RUN_ID
   ```

   The new run allocates one shared Build number and rebuilds every artifact with
   it. Only the Apple jobs with allocation evidence switch to the restricted group.
   Each job runs on one runner, and successful hosted jobs never trigger a local
   copy. A packaging job skipped due to a failed dependency stays hosted in the
   new run. The local jobs receive contents-read access. GitHub and npm publication
   stay on their existing hosted jobs. After the approved run, clear
   `AXIOM_APPLE_FALLBACK_REF` and revoke the tag's runner-group access.

The tag supplies both workflow files and the release source. A tag that predates
this workflow change cannot opt into it via dispatch or by rerunning an old run.

## 0.2.0 routing and RN boundary

The 0.2.0 release continues to publish the stable Windows/Web consumer assets
through the tag-only workflow. The React Native package and its four-platform
physical smoke evidence remain private development materialization until a
separate RN publication contract is accepted. POC-02, POC-03, RF-01 and G3
reference-host workflows are manual-only historical/reference lanes; they do not
run for ordinary pull requests or `main` pushes and are not release dependencies.
