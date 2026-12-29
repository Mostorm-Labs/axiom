# Service-side adapter for the already verified, installed task. Keep the
# endpoint's exclusive ticket and its normal stop/timeout handling intact.
function New-ReleaseTask($endpoint, $schedulerFolder) {
    if ($env:GITHUB_JOB -cne 'build-windows') { throw 'Wrong desktop job' }
    $tracked = [pscustomobject]@{ Endpoint=$endpoint; Folder=$schedulerFolder }
    $tracked | Add-Member ScriptMethod RunEx {
        param($parameters,$flags,$session,$user)
        if ($null -ne $parameters -or $flags -ne 4 -or $session -ne 1 -or $null -ne $user) {
            throw 'Unexpected task invocation'
        }
        $started = $this.Endpoint.RunEx($null,4,1,$null)
        if (!$started) { throw 'Desktop start rejected' }
        try {
            $id = [guid]$started.InstanceGuid
            if ($id -eq [guid]::Empty) { throw 'Missing desktop identity' }
            $file = [IO.File]::Open("$env:EVIDENCE/instance.txt",'CreateNew','Write','None')
            try {
                $bytes = [Text.Encoding]::ASCII.GetBytes($id.ToString())
                $file.Write($bytes,0,$bytes.Length)
            } finally { $file.Dispose() }
        } catch {
            # The endpoint has not received the instance yet. Stop only our
            # own handle and leave the packet alone if exit is uncertain.
            try { Stop-DesktopInstance $started $this.Folder }
            catch { $env:AXIOM_EXIT_UNCONFIRMED = 'true' }
            throw 'Cannot record release desktop instance'
        }
        return $started
    }
    return $tracked
}
