$receipt = @{Entered=$false; Verified=$false}
try {
  [Console]::WriteLine('shell=entered')
  $dir = Join-Path $env:GITHUB_WORKSPACE ('probe-' + $env:GITHUB_RUN_ID)
  # Start in the runner PowerShell, then isolate this step before loading any probe code.
  $keep = 'SystemRoot','windir','ProgramData','COMPUTERNAME','TEMP','TMP','PSExecutionPolicyPreference',
          'GITHUB_RUN_ID','GITHUB_RUN_ATTEMPT','GITHUB_SHA','GITHUB_JOB','RUNNER_NAME',
          'RUNNER_ENVIRONMENT','GITHUB_EVENT_NAME','GITHUB_REF','GITHUB_WORKFLOW_REF'
  foreach ($key in [Environment]::GetEnvironmentVariables().Keys) {
    if ($key -notin $keep) { [Environment]::SetEnvironmentVariable($key,$null,'Process') }
  }
  $env:PATH = "$PSHOME;$env:SystemRoot\System32"
  $env:ComSpec = "$env:SystemRoot\System32\cmd.exe"
  $env:PSModulePath = "$PSHOME\Modules"
  $env:GITHUB_ENV = Join-Path $dir '.git/probe-env'
  $env:GITHUB_OUTPUT = Join-Path $dir '.git/probe-output'
  [Console]::WriteLine('environment=isolated')
  & "$dir/.github/desktop/unsigned-probe.ps1" $receipt *> $null
  if ($LASTEXITCODE -ne 0 -or !$receipt.Entered -or !$receipt.Verified) { throw 'incomplete' }
} catch {
  if (!$receipt.Entered) { [Console]::WriteLine('script=unconfirmed') }
  [Console]::WriteLine('desktop_probe_failed')
  exit 1
}
