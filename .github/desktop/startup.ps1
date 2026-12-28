# Only the inert marker is executable. No signing configuration is supplied.
$ErrorActionPreference = 'Stop'
function Get-StartupResult([int]$Code, [string]$OutputText, [string]$ErrorText) {
    if ($Code -eq 0 -and $OutputText.Trim() -ceq 'AXIOM_ENTRY' -and !$ErrorText) { return 'ok' }
    if ($ErrorText -match 'PSSecurityException|AuthorizationManager') { return 'security-policy' }
    if ($ErrorText -match 'ParserError|ParseException') { return 'parse' }
    if ($ErrorText -match 'FileNotFoundException|FileLoadException') { return 'load' }
    if ($ErrorText -match 'UnauthorizedAccessException') { return 'access' }
    return 'unknown'
}

function Invoke-StartupPair($Directory) {
    $system = Join-Path $env:SystemRoot 'System32'
    $marker = Join-Path $PSScriptRoot 'startup-marker.ps1'
    foreach ($mode in 'inherited','minimal') {
        $stage = 'prepare'
        $process = [Diagnostics.Process]::new()
        try {
            $info = $process.StartInfo
            $info.FileName = Join-Path $system 'WindowsPowerShell\v1.0\powershell.exe'
            $info.Arguments = '-NoProfile -NonInteractive -File "' + $marker + '"'
            $info.WorkingDirectory = $Directory
            $info.UseShellExecute = $false
            $info.RedirectStandardInput = $true
            $info.RedirectStandardOutput = $true
            $info.RedirectStandardError = $true
            if ($mode -ceq 'minimal') {
                $info.EnvironmentVariables.Clear()
                foreach ($key in 'SystemRoot','USERPROFILE','APPDATA','LOCALAPPDATA','RUNNER_TEMP',
                    'GITHUB_RUN_ID','GITHUB_JOB','GITHUB_REF','RUNNER_NAME','COMPUTERNAME') {
                    $value = [Environment]::GetEnvironmentVariable($key)
                    if (!$value) { throw 'missing' }
                    $info.EnvironmentVariables[$key] = $value
                }
                $info.EnvironmentVariables['TEMP'] = $Directory
                $info.EnvironmentVariables['TMP'] = $Directory
                $info.EnvironmentVariables['PATH'] = $system
                $info.EnvironmentVariables['ComSpec'] = Join-Path $system 'cmd.exe'
            }
            $stage = 'create'
            if (!$process.Start()) { throw 'start' }
            $stage = 'capture'
            $process.StandardInput.Close()
            $outTask = $process.StandardOutput.ReadToEndAsync()
            $errTask = $process.StandardError.ReadToEndAsync()
            $process.WaitForExit()
            $stdout = $outTask.GetAwaiter().GetResult()
            $stderr = $errTask.GetAwaiter().GetResult()
            $entry = $stdout.Trim() -ceq 'AXIOM_ENTRY'
            $exitClass = if ($process.ExitCode -eq 0) { 'zero' } else { 'nonzero' }
            $stage = Get-StartupResult $process.ExitCode $stdout $stderr
            Write-Host "Startup $mode entry=$entry exit=$exitClass result=$stage"
            if ($stage -ne 'ok') { throw 'child' }
        } catch { throw "Startup $mode $stage failed" }
        finally { $process.Dispose() }
    }
}

$stage = 'scope'
try {
    if ($env:GITHUB_JOB -cne 'startup' -or $env:RUNNER_NAME -cne 'windows-ci-01' -or
        $env:GITHUB_RUN_ID -cnotmatch '^[1-9][0-9]*$' -or $env:EXPECTED_SHA -cne $env:GITHUB_SHA -or
        $env:CI01_ADMITTED -cne "$env:GITHUB_RUN_ID/$env:GITHUB_SHA") { throw 'scope' }
    $stage = 'parse'
    foreach ($file in 'autosign.ps1','startup-marker.ps1') {
        $errorsFound = $null
        $null = [Management.Automation.Language.Parser]::ParseFile((Join-Path $PSScriptRoot $file),[ref]$null,[ref]$errorsFound)
        if ($errorsFound.Count) { throw 'parse' }
    }
    Write-Host 'Startup parse ok'
    $stage = 'directory'
    . "$PSScriptRoot/fixture-directory.ps1"
    $dir = Join-Path $env:RUNNER_TEMP "sdk-$env:GITHUB_RUN_ID"
    foreach ($part in 'root','EXE','autosign') {
        if ($part -ne 'root') { $dir = Join-Path $dir $part }
        Assert-FixtureDirectory $dir $true ([ref]$stage)
    }
    $policyPresent = [bool]$env:PSExecutionPolicyPreference
    $modulesPresent = [bool]$env:PSModulePath
    Write-Host "Startup inherited process-policy-present=$policyPresent module-path-present=$modulesPresent"
    $stage = 'compare'
    Invoke-StartupPair $dir
} catch {
    if ($stage -ceq 'compare' -and $_.Exception.Message -cmatch '\AStartup (inherited|minimal) (prepare|create|capture|security-policy|parse|load|access|unknown) failed\z') {
        Write-Host $_.Exception.Message
    }
    throw "Startup $stage failed"
}
