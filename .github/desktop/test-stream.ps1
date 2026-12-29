# Inert hosted comparison. Never invoke an endpoint or a scheduler.
$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -cne 'github-hosted' -or [IO.FileStream].Assembly.GetName().Name -ne 'mscorlib' -or
    $PSVersionTable.PSEdition -ne 'Desktop' -or $PSVersionTable.PSVersion.Major -ne 5 -or
    $PSVersionTable.PSVersion.Minor -ne 1) { throw 'Windows PowerShell 5.1 required' }
$failed = $false
Write-Host 'Windows PowerShell 5.1 / .NET Framework'
foreach ($variant in 'legacy','typed') {
    $phase = 'path'
    $cleanup = 'not-run'
    $writer = $null
    $result = 'ok'
    try {
        $ticket = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString('N'))
        $data = 'check-' + (Get-Random -Minimum 100000 -Maximum 999999)
        $phase = 'create'
        $writer = if ($variant -eq 'legacy') {
            [IO.FileStream]::new($ticket,'CreateNew','Write','Read',4096,[IO.FileOptions]::DeleteOnClose)
        } else {
            [IO.FileStream]::new($ticket,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::Read,4096,[IO.FileOptions]::DeleteOnClose)
        }
        $phase = 'write'
        $bytes = [Text.Encoding]::ASCII.GetBytes($data)
        $writer.Write($bytes,0,$bytes.Length)
        $phase = 'flush'
        $writer.Flush()
        $phase = 'read'
        $reader = [IO.File]::Open($ticket,'Open','Read','ReadWrite,Delete')
        try {
            if ([IO.StreamReader]::new($reader).ReadToEnd() -cne $data) { throw 'content' }
        } finally { $reader.Dispose() }
    } catch {
        $result = if ($phase -eq 'create' -and $_.FullyQualifiedErrorId -eq 'MethodCountCouldNotFindBest') {
            'ambiguous-overload'
        } else { $phase }
    } finally {
        if ($null -ne $writer) {
            try {
                $writer.Dispose()
                if (Test-Path -LiteralPath $ticket -ErrorAction Stop) { throw 'remaining' }
                $cleanup = 'ok'
            } catch { $cleanup = 'failed'; $failed = $true }
        }
    }
    Write-Host "Stream $variant $result cleanup=$cleanup"
    if ($result -ne 'ok' -and !($variant -eq 'legacy' -and $result -eq 'ambiguous-overload')) {
        $failed = $true
    }
}
if ($failed) { throw 'Stream regression' }
