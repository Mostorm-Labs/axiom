# Hosted test double for identity.ps1. No scheduled task, installation, UI or signer.
. "$PSScriptRoot/endpoint.ps1"
$identity = [Security.Principal.WindowsIdentity]::GetCurrent().User
$ui = [Security.Principal.SecurityIdentifier]::new('S-1-5-21-1-2-3-9001')
$ticketPath = Join-Path $env:ProgramData 'test-ticket'
$folder = [pscustomobject]@{}
$folder | Add-Member ScriptMethod GetTask {
    $item = [pscustomobject]@{State=3;LastTaskResult=0}
    $item | Add-Member ScriptMethod GetInstances { param($flags) @{Count=0} }
    return $item
}
function Get-DesktopEndpoint($folder,$sid) {
    $task = [pscustomobject]@{Template=[IO.File]::ReadAllText("$PSScriptRoot/Run-Axiom-SDK.cmd.in")}
    $task | Add-Member ScriptMethod RunEx {
        $stream = [IO.File]::Open($ticketPath,'Open','Read','ReadWrite,Delete')
        try { $text = [IO.StreamReader]::new($stream).ReadToEnd() } finally { $stream.Dispose() }
        $ticket = Read-DesktopTicket $text ([DateTimeOffset]::UtcNow.ToUnixTimeSeconds())
        $dir = Join-Path $env:ProgramData ('AxiomUI-' + $ticket.id)
        $env:AX_PACKET = Join-Path $dir 'request.zip'
        $env:AX_SHA = $ticket.packet
        $expected = $this.Template.Replace("`r`n","`n").Replace("`n","`r`n").Replace('__RUN__',$ticket.run).Replace('__PACKET_ID__',$ticket.id).Replace('__PACKET_SHA__',$ticket.packet)
        if ((Get-FileHash -LiteralPath $env:AX_PACKET).Hash -cne $ticket.packet -or
            (Get-FileHash -LiteralPath "$dir/Run.cmd").Hash -cne $ticket.launcher -or
            [IO.File]::ReadAllText("$dir/Run.cmd") -cne $expected) { throw 'launcher' }
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $payload = Join-Path $dir 'payload'
        [IO.Compression.ZipFile]::ExtractToDirectory($env:AX_PACKET,$payload)
        Assert-DesktopRequest $ticket ([IO.File]::ReadAllText("$payload/request.json") | ConvertFrom-Json)
        Push-Location -LiteralPath $payload
        try {
            # Exercise the packaged Python, consumer import, digest and response. Stub only UI and compiler availability.
            & "$payload/py/python.exe" -I -B -c "import os,runpy,shutil,sys; from pathlib import Path
probe=runpy.run_path('worker.py')
assert callable(runpy.run_path('consumer.py')['session'])
runpy.run_path=lambda _: {'session':lambda:1}
shutil.which=lambda _: '14.51.cl.exe'
sys.exit(probe['consume'](Path.cwd(), Path(os.environ['AX_PACKET']), os.environ['AX_SHA']))"
            if ($LASTEXITCODE) { throw 'worker' }
        } finally { Pop-Location }
        return [pscustomobject]@{EnginePID=0}
    }
    return $task
}
