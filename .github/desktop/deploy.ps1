param([switch]$LocalSetup,[switch]$Remove)
$ErrorActionPreference = 'Stop'
$phase = 'host'
$installation = $null
try {
    if ($env:COMPUTERNAME -ine 'DESKTOP-K2JOAVI' -or $PSVersionTable.PSEdition -ne 'Desktop' -or
        ![Environment]::Is64BitProcess) { throw 'host' }
    $caller = [Security.Principal.WindowsIdentity]::GetCurrent()
    if ($LocalSetup) {
        if ($env:GITHUB_ACTIONS -or !([Security.Principal.WindowsPrincipal]::new($caller)).IsInRole(
                [Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'local' }
        $phase = 'runner-service'
        $services = @(Get-CimInstance Win32_Service -Filter "Name LIKE 'actions.runner.%.windows-ci-01'" -Property StartName)
        if ($services.Count -ne 1) { throw 'service' }
        $account = $services[0].StartName -replace '^\.\\',"$env:COMPUTERNAME\"
        if ($account -eq 'LocalSystem') { $service = 'S-1-5-18' }
        else { $service = [Security.Principal.NTAccount]::new($account).Translate([Security.Principal.SecurityIdentifier]).Value }
    } else {
        if ($Remove -or $env:GITHUB_JOB -cne 'deploy' -or $env:RUNNER_NAME -cne 'windows-ci-01' -or
            $env:GITHUB_REF -cnotin 'refs/heads/main','refs/heads/luckievan/ci01-preinstalled' -or
            $env:EXPECTED_SHA -cne $env:GITHUB_SHA -or
            $env:CI01_ADMITTED -cne "$env:GITHUB_RUN_ID/$env:GITHUB_SHA"  -or $env:GITHUB_ACTOR -cne 'luckievan' -or
            $env:GITHUB_REPOSITORY_ID -cne '1306396623' -or $env:GITHUB_RUN_ATTEMPT -cne '1' -or
            $env:GITHUB_EVENT_NAME -cne 'workflow_dispatch' -or $env:GITHUB_SHA -cnotmatch '^[a-f0-9]{40}$' -or
            (git rev-parse HEAD) -cne $env:GITHUB_SHA) { throw 'scope' }
        $service = $caller.User.Value
    }
    . "$PSScriptRoot/compatibility.ps1"
    . "$PSScriptRoot/endpoint.ps1"
    . "$PSScriptRoot/provision.ps1"
    $phase = 'desktop-identity'
    $desktop = Resolve-AxiomSetting $env:AXIOM_UI_SID ([Environment]::GetEnvironmentVariable('AXIOM_UI_SID','Machine')) { Get-RxDesktopSid }
    $state = @{}
    if ((Get-SessionStatus $state) -ne 'SESSION_CONFIRMED' -or $state.owner -cne $desktop -or
        $service -eq $desktop -or !(Test-OrdinaryDesktop $desktop)) { throw 'identity' }
    $phase = 'idle'
    $scheduler = New-Object -ComObject Schedule.Service
    $scheduler.Connect()
    $folder = $scheduler.GetFolder('\')
    $names = 'python.exe','ctest.exe','axiom_windows_public_adapter_tests.exe','axiom_example.exe',
             'axiom_c_loader.exe','axiom_bridge_tests.exe','axiom_nearhub_consumer.exe'
    $filter = "SessionId = 1 AND (" + (($names | ForEach-Object { "Name = '$_'" }) -join ' OR ') + ')'
    $workers = @(Get-CimInstance Win32_Process -Filter $filter -Property ExecutablePath -ErrorAction Stop)
    if (!(Test-AxiomWorkersIdle $workers) -or !(Test-AxiomTasksIdle $folder) -or
        @(Get-CimInstance Win32_Process -Filter "CommandLine LIKE '%Invoke-NearCastRxDesktopTests.ps1%'" -Property ProcessId).Count) { throw 'busy' }
    $phase = 'provision'
    $installation = Install-AxiomEndpoint $scheduler $folder $service $desktop -Remove:$Remove
    if ($Remove) { Write-Host 'Removed Axiom endpoint'; return }
    if ($LocalSetup) { Write-Host 'Installed. Runner acceptance still required.'; return }
    foreach ($cancel in $false,$true) {
        $phase = if ($cancel) { 'stop-check' } else { 'session-challenge' }
        $task = Get-DesktopEndpoint $folder $desktop
        Confirm-AxiomEndpoint $task $folder $cancel
    }
    $null = Get-DesktopEndpoint $folder $desktop
    Write-Host 'Axiom endpoint accepted under the runner identity'
} catch {
    $reason = if ($_.Exception.GetBaseException().HResult -eq -2147024891) { 'access-denied' } else { 'unavailable' }
    if ($phase -eq 'provision') { $reason = Get-InstallDiagnostic $_.Exception }
    if ($installation -eq 'created') {
        try {
            Install-AxiomEndpoint $scheduler $folder $service $desktop -Remove
            Write-Host 'Rolled back new endpoint'
        } catch { Write-Host '::warning::Endpoint rollback incomplete. Operator inspection required.' }
    }
    Write-Host "::error::Axiom endpoint $phase $reason"
    exit 1
}
