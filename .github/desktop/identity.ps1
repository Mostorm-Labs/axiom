# For formal releases, use the installed endpoint task as the packet recipient.
# The endpoint policy and installed files are verified before its principal is used.
if ($env:RUNNER_NAME -ceq 'windows-ci-01' -and $env:GITHUB_JOB -ceq 'build-windows') {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent().User
    . "$PSScriptRoot/endpoint.ps1"
    $scheduler = New-Object -ComObject 'Schedule.Service'
    $scheduler.Connect()
    $folder = $scheduler.GetFolder('\')
    . "$PSScriptRoot/desktop-recipient.ps1"
    $ui = Get-AxiomDesktopRecipient $folder $identity
} else {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent().User
    if ($env:RUNNER_NAME -ceq 'windows-ci-01') {
        . "$PSScriptRoot/compatibility.ps1"
        $sessionState = @{}
        if ((Get-SessionStatus $sessionState) -cne 'SESSION_CONFIRMED') { throw 'Session unavailable' }
        $desktop = @($sessionState.owner)
    } else {
        $desktop = @(Get-CimInstance Win32_Process -Filter "Name='explorer.exe' AND SessionId=1" |
            ForEach-Object { (Invoke-CimMethod -InputObject $_ -MethodName GetOwnerSid).Sid } | Sort-Object -Unique)
    }
    if ($desktop.Count -ne 1 -or $desktop[0] -notmatch '^S-1-5-21-' -or $desktop[0] -eq $identity.Value) {
        throw 'No distinct confirmed ordinary desktop in session 1'
    }
    $ui = [Security.Principal.SecurityIdentifier]::new($desktop[0])

    if ($env:RUNNER_NAME -ceq 'windows-ci-01' -and
        ($env:AXIOM_UI_SID -cnotmatch '^S-1-5-21-[0-9-]+$' -or $ui.Value -cne $env:AXIOM_UI_SID)) {
        throw 'Expected the dedicated Axiom desktop'
    }
}
