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


## Web-only npm preview

In Actions, run **Axiom SDK and demo release** with **Web only** set to
`validate` and the branch or tag you want to check. Leave the release and
browser diagnostic toggles off. The CLI equivalent is

```sh
gh workflow run sdk-preview-release.yml --ref <branch-or-tag> -f web_preview=validate
```

This builds the selected commit and exercises the same Chrome/WebGL2 and
external npm consumers as the release on a GitHub-hosted Windows runner.
Download `axiom-web-preview-npm-1` and install its `.tgz` directly with
`npm install ./mostorm-axiom-<version>.tgz`. The Web evidence artifact retains
the consumer results and tarball checksum.

Use `-f web_preview=publish --ref main` to publish that run's verified tarball
to the private `@mostorm` registry under `web-preview`. The npm version is
`X.Y.Z-web.<GitHub run ID>.<attempt>`; SDK/API build identity remains
`X.Y.Z.Build` and is recorded with the exact commit in the manifest. Install
by exact npm version to reproduce a specific build. The rolling dist-tag
supports `npm install @mostorm/axiom@web-preview`. Validation, PRs and the browser
diagnostic have no npm publishing credential. Stable releases continue to use
the tag-based workflow and the `latest` npm tag.

Start a new dispatch for another build. Preview packaging and publishing
require attempt 1. After a publication error, confirm registry state for that
exact version and run before starting a fresh dispatch.

## WeCom publication notification

The hosted notification job runs after GitHub assets and all six stable npm
packages publish successfully, or after an explicit Web preview publish and
registry readback. PRs, validation runs and partial publications skip the job.

The full release message compares against the preceding published stable SDK
tag. A Web preview captures the previous `web-preview` package manifest before
moving the dist-tag. It can use the stable npm package or its verified GitHub
release manifest when preview history is empty. When no verified history
exists, the message says so. Changes use exact source commits, and the
comparison link covers the full range even if the message list is truncated.
Both messages show the published artifact's SDK build number and link directly
to its source commit.

`WECOM_ROBOTS_KEY` holds the raw key from the destination robot's webhook URL.
A successful send recorded by Actions suppresses later sends in the same run.
If a delivery times out, confirm whether the message arrived before manually
rerunning the notification.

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

## 0.2.0 routing and RN boundary

The 0.2.0 release continues to publish the stable Windows/Web consumer assets
through the tag-only workflow. The React Native package and its four-platform
physical smoke evidence remain private development materialization until a
separate RN publication contract is accepted. POC-02, POC-03, RF-01 and G3
reference-host workflows are manual-only historical/reference lanes; they do not
run for ordinary pull requests or `main` pushes and are not release dependencies.
