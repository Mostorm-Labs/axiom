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
    & git clone --quiet --no-hardlinks --no-checkout --local -- $source $target
    if ($LASTEXITCODE -ne 0) { throw 'Cannot stage source' }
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
    & git -C $target -c advice.detachedHead=false checkout --quiet --detach $spec[1]
    if ($LASTEXITCODE -ne 0) { throw 'Cannot materialize source' }
    $head = & git -C $target rev-parse HEAD
    if ($LASTEXITCODE -ne 0 -or $head.Trim() -cne $spec[1]) { throw 'Wrong private source revision' }
    # The local source is only a transport, never an alternative authenticated remote.
    & git -C $target remote set-url origin 'https://github.com/Mostorm-Labs/axiom.git'
    if ($LASTEXITCODE -ne 0) { throw 'Cannot set source remote' }
}
