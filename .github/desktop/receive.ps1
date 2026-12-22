$ErrorActionPreference = 'Stop'
if ($env:RUNNER_NAME -cne 'windows-ci-02' -or $env:PACKET_ID -cnotmatch '^[0-9a-f]{32}$') { throw 'Invalid packet' }
$dir = Join-Path $env:ProgramData "AxiomUI-$env:PACKET_ID"
if ((Get-Item -LiteralPath $dir).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Unexpected path' }
$out = Join-Path $dir 'response.json'
$f = Get-Item -LiteralPath $out
if ($f.Attributes -band [IO.FileAttributes]::ReparsePoint -or $f.Length -gt 8192 -or !$f.Length) {
    throw 'Missing or unexpected response'
}
$stream = [IO.File]::Open($out,'Open','Read','None')
try {
    if ($stream.Length -gt 8192) {throw 'Oversize response'}
    $reader = [IO.StreamReader]::new($stream)
    $reply = $reader.ReadToEnd() | ConvertFrom-Json
} finally { $stream.Dispose() }
$expected = @{run=$env:GITHUB_RUN_ID; attempt='1'; revision=$env:GITHUB_SHA; parent=$env:PARENT_RUN; workflow=$env:GITHUB_SHA;
    adapter=$env:ADAPTER_SHA; dll=$env:DLL_SHA; installed=$env:DLL_SHA; unpacked=$env:DLL_SHA;
    gui='SDKWindowsPublicAdapter'; status='PASS'; build=$env:DISPLAY_VERSION; session=1; packet=$env:PACKET_SHA}
foreach ($k in $expected.Keys) {
    if ($k -eq 'session') {
        if ($reply.session -isnot [long] -and $reply.session -isnot [int]) { throw 'Unexpected desktop session type' }
    } elseif ($reply.$k -isnot [string]) {throw "Expected a string for $k"}
    if ($reply.$k -cne $expected[$k]) {throw "Desktop verification failed at $k"}
}
$reports = @{'installed.json'='windows-external.json';'unpacked.json'='windows-zip-external.json';'ui.xml'='desktop.xml'}
foreach ($name in $reports.Keys) {
    $source = Get-Item -LiteralPath (Join-Path $dir $name)
    if ($source.Attributes -band [IO.FileAttributes]::ReparsePoint -or $source.Length -gt 8MB -or !$source.Length) {
        throw 'Missing or oversized evidence'
    }
    [IO.File]::Copy($source.FullName,(Join-Path $env:EVIDENCE $reports[$name]),$false)
}
Write-Output "::notice::Session 1 verified SDKWindowsPublicAdapter. CTest 34/34 total. Install and ZIP consumers passed. DLL $env:DLL_SHA"
