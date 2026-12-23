# Run only in the limited desktop task. Never use a logged-in Chrome profile.
$ErrorActionPreference = 'Stop'
function Write-ProbeStage([string]$stage) {
    [IO.File]::WriteAllText((Join-Path $PSScriptRoot 'response.json'),$stage)
}
Write-ProbeStage 'session'
if ((Get-Process -Id $PID).SessionId -ne 1 -or ![Environment]::UserInteractive -or
    ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Expected a limited interactive Session 1'
}
Write-ProbeStage 'd3d12'
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class GraphicsProbe {
    [DllImport("d3d12.dll")]
    public static extern int D3D12CreateDevice(IntPtr adapter, int level, ref Guid iid, out IntPtr device);
}
'@
$iid = [guid]'189819f1-1db6-4b57-be54-1821339b85f7'
$device = [IntPtr]::Zero
$hr = [GraphicsProbe]::D3D12CreateDevice([IntPtr]::Zero,0xb000,[ref]$iid,[ref]$device)
if ($hr -ne 0 -or $device -eq [IntPtr]::Zero) { throw 'D3D12 device unavailable' }
[void][Runtime.InteropServices.Marshal]::Release($device)
Write-ProbeStage 'chrome'
$chrome = Join-Path $env:ProgramFiles 'Google\Chrome\Application\chrome.exe'
$root = Join-Path $env:TEMP ('axiom-probe-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($root)
try {
    $page = Join-Path $root 'probe.html'
    @'
<body><canvas width="4" height="4"></canvas><script>
const gl = document.querySelector('canvas').getContext('webgl2')
const info = gl.getExtension('WEBGL_debug_renderer_info')
const gpu = gl.getParameter(info.UNMASKED_RENDERER_WEBGL)
gl.clearColor(1,0,0,1)
gl.clear(gl.COLOR_BUFFER_BIT)
const pixel = new Uint8Array(4)
gl.readPixels(0,0,1,1,gl.RGBA,gl.UNSIGNED_BYTE,pixel)
if (gl.getError() === gl.NO_ERROR && pixel.join() === '255,0,0,255' &&
    /NVIDIA|Intel|AMD|Radeon/i.test(gpu) && !/SwiftShader|WARP|Basic Render|llvmpipe|software/i.test(gpu))
  document.body.textContent = 'AXIOM_GPU_OK'
</script></body>
'@ | Set-Content -LiteralPath $page -Encoding ASCII
    $argsList = '--headless=new --no-first-run --disable-background-networking --disable-extensions --enable-gpu --user-data-dir="' + $root + '\profile" --dump-dom "' + ([uri]$page).AbsoluteUri + '"'
    $browser = 'Chrome'
    if (!(Test-Path -LiteralPath $chrome)) {
        $chrome = Join-Path ${env:ProgramFiles(x86)} 'Google\Chrome\Application\chrome.exe'
    }
    if (!(Test-Path -LiteralPath $chrome)) {
        $browser = 'Edge'
        $chrome = Join-Path ${env:ProgramFiles(x86)} 'Microsoft\Edge\Application\msedge.exe'
    }
    if (!(Test-Path -LiteralPath $chrome)) {
        Write-ProbeStage 'no-browser'
        throw 'No system browser'
    }
    Write-ProbeStage 'launch'
    $proc = Start-Process -FilePath $chrome -ArgumentList $argsList -PassThru -RedirectStandardOutput "$root\result.txt" -RedirectStandardError "$root\chrome.log"
    Write-ProbeStage 'browser'
    if (!$proc.WaitForExit(60000)) { $proc.Kill(); throw 'Chrome timed out' }
    $proc.WaitForExit()
    Write-ProbeStage 'webgl2'
    if (!(Test-Path "$root\result.txt") -or !(Get-Item "$root\result.txt").Length -or (Get-Content "$root\result.txt" -Raw) -notmatch '<body>AXIOM_GPU_OK\s*</body>') { throw 'Hardware WebGL2 readback failed' }
    Write-ProbeStage 'cleanup'
} finally {
    Remove-Item -LiteralPath $root -Recurse -Force
}
Write-ProbeStage "D3D12+WebGL2+$browser"
