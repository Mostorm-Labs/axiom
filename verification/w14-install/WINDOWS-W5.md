# Windows x64 W5 installation and recovery

This local candidate runs the existing W5 owner, private Python worker and
Native Session. The regular MCP package, CLI and SDK public entry points
stay separate. Only an actual AXMB host check exercises this path.
The earlier Windows Scene runner still reports its historical POSIX
prerequisites separately. Missing `fcntl` still blocks the original W5
host. Use the explicit checks below for the Windows adapter.

## Prerequisites

Use a clean Axiom revision, trusted x64 CPython 3.12.10 or newer, Node
22.14 or newer, a matching Native SDK and a private, fixed local NTFS
volume. Keep the work area, interpreter and dependencies under the
operator's control. Use a fresh working directory outside the source files
for each install and each run. Isolate user and temporary directories,
use empty npm user/global configs and exclude ambient npm credentials.
The repository root is the working directory for the commands below.
Supply absolute paths in `$Work`, `$SkiaRoot`, `$SDK` (new install)
and, for the optional historical drill, `$Old` and `$OldSDK`.

The worker pins directory components and verifies the final volume and
file ID. Store and project directories must be created with CPython
`os.mkdir(path, 0o700)`. Node's mode argument does not establish that
Windows DACL. The user must own the directory and files, with allow
entries restricted to self, OWNER RIGHTS, SYSTEM and Administrators.
The worker retains an exclusive, non-inherited lock handle for the
Session lifetime. It rejects reparse points and multi-link files. Only
the checkpoint and managed project can be replaced under this lock.
An authorized save-as uses a separate directory and never overwrites.
Writes flush the staged file, publish by relative rename and flush the
open directory. A failure after publication has an unknown outcome.
Stop the writer and inspect the checkpoint and file before any new
action. Keep a pending marker and never replay the request.

## Current candidate

Use the locked core, Semantic and Skia setup described in the Windows
section of [the W14 guide](README.md). Run in the MSVC x64 environment.
The first dependency preparation may contact the public npm registry.
Use a private warmed cache for all subsequent installs. Check each exit
code before moving on. The examples assume a PowerShell session that
stops on native errors.

```powershell
$Revision = git rev-parse HEAD
$env:PYTHONUTF8 = '1'
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:npm_config_update_notifier = 'false'
$env:npm_config_audit = 'false'
$env:npm_config_fund = 'false'
$V = 'verification/w14-install'
$Now = Join-Path $Work current
New-Item -ItemType Directory -Path "$Now/packs"
python -B verification/w13-native-mcp/prepare-typescript.py --output "$Work/prep"
python -B tools/release/build_native_sdk.py --target windows-x64 --offline `
  --build "$Work/build" --output $SDK --skia-install-root $SkiaRoot
python -B tools/release/headless_package.py --platform windows-x64 `
  --dependencies "$Work/prep/mcp/node_modules" --output "$Now/stage"
npm.cmd pack "$Now/stage" --ignore-scripts --offline --pack-destination "$Now/packs"
$Tar = "$Now/packs/mostorm-axiom-headless-local-0.1.0.tgz"
Get-FileHash -Algorithm SHA256 -LiteralPath $Tar
python -B "$V/make-consumer-lock.py" --platform windows-x64 --revision $Revision `
  --lock packages/axiom-mcp/package-lock.json --output "$Now/npm" --tarball $Tar
npm.cmd ci --prefix "$Now/npm" --offline --ignore-scripts --no-audit --no-fund
python -I -B -S -X utf8 "$V/windows-w5.py" --revision $Revision `
  --sdk $SDK --consumer "$Now/npm" --output "$Work/current-check"
```

Verify the archive against a trusted digest when consuming a package
from elsewhere. The runner compares the installed manifest with the
archive, verifies the exact dependency set and installed file hashes,
validates the Native inventory and reads the loaded DLL version.
It stages a private copy of the trusted Python executable with matching
ICU data for each SDK. It runs each probe from the isolated output,
with no source-built Node modules on the consumer path. It preserves
per-step output and writes `results.json`. Only the product's loopback
gateway is used for the official client.

## Optional historical compatibility drill

Use an unmodified clean checkout at
`e9c8bfa4af681ff7f34978ee4f5573715bd18e85`. Build its own Windows x64
2.10.0.0 SDK with that revision's `tools/release/build_native_sdk.py`
and the same locked packages. The old builder expects the verified Skia
install under its own `.deps/skia-sdk/windows-x64-d3d12/release`.
Provide an independent copy and verify the lock first. The Windows
repack explicitly records the current OS adapter revision. It preserves
the historical host owner, project codec, SDK facade, dependencies and
Runtime. The adapter is required for this local exercise. Original
Windows rollback remains unqualified.

```powershell
$Prior = Join-Path $Work historical
$OldRevision = git -C $Old rev-parse HEAD
New-Item -ItemType Directory -Path "$Prior/packs"
python -B verification/w13-native-mcp/prepare-typescript.py --offline `
  --headless-old-source $Old --output "$Work/oldprep"
python -B "$V/repack-old.py" --windows-adapter --old-source $Old `
  --dependencies "$Work/oldprep/mcp/node_modules" --output "$Prior/stage"
npm.cmd pack "$Prior/stage" --ignore-scripts --offline --pack-destination "$Prior/packs"
$OldTar = "$Prior/packs/mostorm-axiom-headless-local-0.0.0.tgz"
Get-FileHash -Algorithm SHA256 -LiteralPath $OldTar
python -B "$V/make-consumer-lock.py" --platform windows-x64 --revision $OldRevision `
  --adapter-revision $Revision --lock "$Old/packages/axiom-mcp/package-lock.json" `
  --output "$Prior/npm" --tarball $OldTar
npm.cmd ci --prefix "$Prior/npm" --offline --ignore-scripts --no-audit --no-fund
python -I -B -S -X utf8 "$V/windows-w5.py" --revision $Revision `
  --sdk $SDK --consumer "$Now/npm" --old-sdk $OldSDK --old-consumer "$Prior/npm" `
  --output "$Work/version-check"
```

Each phase must stop before the next starts. The new process checks the
managed identity, revision and hash, acquires fresh authority, adds one
object and publishes a distinct AXMB. The runner compares the source,
earlier exports and sentinel. Its exit status covers only the selected
checks. See [observed Windows results](WINDOWS-W5-RESULTS.md) for the
remaining gates.
