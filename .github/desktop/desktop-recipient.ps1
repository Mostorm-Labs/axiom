# Read the already installed endpoint principal; do not use a configured UI account.
# The endpoint policy and installed files must pass before granting it access.
function Get-AxiomDesktopRecipient($folder, [Security.Principal.SecurityIdentifier]$service) {
    $principal = $folder.GetTask($endpointName).Definition.Principal.UserId
    if ($principal -isnot [string] -or [string]::IsNullOrWhiteSpace($principal)) { throw 'Desktop endpoint unavailable' }
    if ($principal -cmatch '^S-1-5-21-\d+-\d+-\d+-\d+$') { $sid = $principal }
    else { $sid = Resolve-EndpointAccount $principal }
    if ($sid -cnotmatch '^S-1-5-21-\d+-\d+-\d+-\d+$' -or $sid -ceq $service.Value) {
        throw 'Desktop endpoint access unavailable'
    }
    $ui = [Security.Principal.SecurityIdentifier]::new($sid)
    $null = Get-DesktopEndpoint $folder $ui.Value
    return $ui
}
