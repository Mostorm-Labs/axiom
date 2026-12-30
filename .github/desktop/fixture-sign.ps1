# Python returns private digests to this scope, never to the job log.
function Invoke-FixtureFile([string]$Action) {
    $env:AXIOM_FIXTURE_ACTION = $Action
    $lines = @(& $exe -E -s -S -B -u "$PSScriptRoot/diagnostic.py" 2>$null)
    if ($LASTEXITCODE -or $lines.Count -ne 2 -or $lines[0] -cne 'Fixture python-entry') { throw 'file' }
    return $lines[1]
}

function Invoke-FixtureSigning($Item, $Kind, $Digest, [ref]$Phase, [ref]$Receipt) {
    $label = if ($Receipt) { 'Product' } else { 'Fixture' }
    $name = if ($Kind -ceq 'EXE') { 'axiom_example.exe' } else { 'axiom.dll' }
    $work = Join-Path $Item 'autosign'
    $Phase.Value = 'input'
    if ((Get-FileHash -LiteralPath (Join-Path $work $name)).Hash -ine $Digest) { throw 'changed' }
    Push-Location -LiteralPath $work
    try {
        $Phase.Value = 'wrapper'
        Write-Host "$label $Kind invoking wrapper"
        # Same job shell as RX. The wrapper synchronously waits for cmd and exits with a stage code.
        $global:LASTEXITCODE = -1
        & "$PSScriptRoot/autosign.ps1" *> $null
        $code = $LASTEXITCODE
        if ($code -ne 0) {
            if ($code -in (31..40)) { $Phase.Value = "wrapper-$code" }
            throw 'batch'
        }
    } finally { Pop-Location }
    Write-Host "$label $Kind wrapper returned zero"
    $Phase.Value = 'PE'
    if ($Receipt) {
        $signed = Invoke-ProductCheck $Kind
    } else {
        $env:AXIOM_FIXTURE_DIGEST = $Digest
        try { $signed = Invoke-FixtureFile check }
        finally { Remove-Item Env:AXIOM_FIXTURE_DIGEST -ErrorAction SilentlyContinue }
    }
    if ($signed -ceq 'unchanged') {
        Write-Host "$label $Kind unchanged unsigned output"
        return 'item-failed'
    }
    if ($signed -cnotmatch '^[a-f0-9]{64}$') { throw 'digest' }
    Write-Host "$label $Kind PE consistent"
    $path = Join-Path $work "private/all_files/$name"
    $lock = [IO.File]::Open($path,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
    try {
        if ((Get-FileHash -LiteralPath $path).Hash -ine $signed) { throw 'changed' }
        $Phase.Value = 'signature-query'
        $sig = Get-AuthenticodeSignature -LiteralPath $path
        $Phase.Value = 'authenticode'
        if ($sig.Status -ne 'Valid' -or $sig.SignatureType -ne 'Authenticode') { throw 'invalid' }
        $Phase.Value = 'signer'
        $hash = [Security.Cryptography.SHA256]::Create().ComputeHash($sig.SignerCertificate.RawData)
        if ([BitConverter]::ToString($hash).Replace('-', '') -ine $env:AXIOM_RUN_SIGNER_DIGEST) { throw 'pin' }
        $Phase.Value = 'readback'
        if ((Get-FileHash -LiteralPath $path).Hash -ine $signed) { throw 'changed' }
        $Phase.Value = 'timestamp'
        if (!$sig.TimeStamperCertificate) {
            Write-Host "$label $Kind missing timestamp"
            return 'item-failed'
        }
        Write-Host "$label $Kind signature signer timestamp verified"
        if ($Receipt) { $Receipt.Value = $signed }
        return 'verified'
    } finally { $lock.Dispose() }
}
