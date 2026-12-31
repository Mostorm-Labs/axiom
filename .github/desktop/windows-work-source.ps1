# Materialize only the already-reviewed Git objects into the private workspace.
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_JOB -cne 'build-windows' -or $env:RUNNER_NAME -cne 'windows-ci-01' -or
    $env:GITHUB_RUN_ID -cnotmatch '^[1-9][0-9]*$' -or $env:GITHUB_SHA -cnotmatch '^[0-9a-f]{40}$' -or
    $env:CONTROL_SHA -cnotmatch '^[0-9a-f]{40}$' -or !$env:AXIOM_WINDOWS_RUN_ROOT) { throw 'Invalid source scope' }
foreach ($spec in @(@('g',$env:CONTROL_SHA),@('w',$env:GITHUB_SHA))) {
    $name = $spec[0] + $env:GITHUB_RUN_ID
    $source = Join-Path $env:GITHUB_WORKSPACE $name
    $target = Join-Path $env:AXIOM_WINDOWS_RUN_ROOT $name
    foreach ($path in $source,$env:AXIOM_WINDOWS_RUN_ROOT) {
        $entry = Get-Item -LiteralPath $path -Force
        if (!$entry.PSIsContainer -or ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Invalid source directory' }
    }
    if (Test-Path -LiteralPath $target) { throw 'Stale private source directory' }
    & git -C $source rev-parse HEAD | ForEach-Object { if ($_.Trim() -cne $spec[1]) { throw 'Wrong source revision' } }
    if ($LASTEXITCODE -ne 0) { throw 'Cannot verify source revision' }
    $shallow = & git -C $source rev-parse --is-shallow-repository
    if ($LASTEXITCODE -ne 0 -or $shallow -cnotin 'true','false') { throw 'Cannot inspect source history' }
    if ($shallow -ceq 'true') {
        # A shallow local clone invokes upload-pack, which cannot read blobs omitted
        # by the runner's partial checkout. Pack only locally present objects of
        # the reviewed commit. Never copy credentials, hooks, alternates or links.
        & git init --quiet $target
        if ($LASTEXITCODE -ne 0) { throw 'Cannot initialize private source' }
        # Actions fetches just one SHA. Check that exact boundary before letting
        # Git enumerate it natively, without a PowerShell text pipe or a BOM.
        $commits = @(& git --no-lazy-fetch --no-replace-objects -C $source rev-list --all --max-count=2)
        if ($LASTEXITCODE -ne 0 -or $commits.Count -ne 1 -or $commits[0] -cne $spec[1]) { throw 'Unexpected source history' }
        $pack = Join-Path $target '.git/objects/pack/pack'
        & git --no-lazy-fetch --no-replace-objects -C $source pack-objects --all --missing=allow-promisor --quiet --window=0 $pack | Out-Null
        if ($LASTEXITCODE -ne 0) { throw 'Cannot stage source objects' }
        [IO.File]::WriteAllText((Join-Path $target '.git/shallow'), ($spec[1] + "`n"), [Text.Encoding]::ASCII)
    } else {
        & git clone --quiet --no-hardlinks --no-checkout --local -- $source $target
        if ($LASTEXITCODE -ne 0) { throw 'Cannot stage source' }
    }
    $sparse = Join-Path $source '.git/info/sparse-checkout'
    if (Test-Path -LiteralPath $sparse -PathType Leaf) {
        & git -C $target config core.sparseCheckout true
        if ($LASTEXITCODE -ne 0) { throw 'Cannot configure source scope' }
        $cone = & git -C $source config --bool core.sparseCheckoutCone
        if ($LASTEXITCODE -notin 0,1) { throw 'Cannot inspect source scope' }
        & git -C $target config core.sparseCheckoutCone $(if ($cone -ceq 'true') { 'true' } else { 'false' })
        if ($LASTEXITCODE -ne 0) { throw 'Cannot configure source scope' }
        Copy-Item -LiteralPath $sparse -Destination (Join-Path $target '.git/info/sparse-checkout')
    }
    & git --no-lazy-fetch -C $target -c remote.origin.promisor=true checkout --quiet --detach $spec[1]
    if ($LASTEXITCODE -ne 0) { throw 'Cannot materialize source' }
    $head = & git -C $target rev-parse HEAD
    if ($LASTEXITCODE -ne 0 -or $head.Trim() -cne $spec[1]) { throw 'Wrong private source revision' }
    # A sparse checkout can return success even if writing a selected blob failed.
    & git --no-lazy-fetch -C $target diff-index --quiet HEAD --
    if ($LASTEXITCODE -ne 0) { throw 'Incomplete private source checkout' }
    & git -C $target config remote.origin.url 'https://github.com/Mostorm-Labs/axiom.git'
    if ($LASTEXITCODE -ne 0) { throw 'Cannot set source remote' }
}
