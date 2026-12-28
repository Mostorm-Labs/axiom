# Parse one installed launcher as data. Line order is lexical, not execution order.
$ErrorActionPreference = 'Stop'
function Get-HandoffFacts([string]$source) {
    # Never resolve a module, assembly or external script during inspection.
    if (($source -replace '`','') -match '\busing\s+(module|assembly)\b') { throw 'unsupported' }
    $tokens = $null
    $errors = $null
    $tree = [Management.Automation.Language.Parser]::ParseInput($source,[ref]$tokens,[ref]$errors)
    if ($errors.Count) { throw 'syntax' }
    $patterns = [ordered]@{
        task_lookup='Get-ScheduledTask|\.GetTask\s*\(|schtasks.+/query'
        task_register='Register-ScheduledTask|\.RegisterTask(Definition)?\s*\(|schtasks.+/create'
        task_start='Start-ScheduledTask|\.Run(Ex)?\s*\(|schtasks.+/run'
        task_remove='Unregister-ScheduledTask|\.DeleteTask\s*\(|schtasks.+/delete'
        task_state='LastTaskResult|LastRunTime|ScheduledTaskInfo'
        session='WTS|SessionId|quser|query session|explorer\.exe|interactive'
        unlock='unlock|LogonUI|OpenInputDesktop'
        agent_hint='agent|broker|listener|worker|daemon'
        pipe_hint='NamedPipe|pipe\\'
        rx_hint='NearCast|RxDesktop'
        repository='GITHUB_REPOSITORY|repository'
        fixed_drive='[A-Za-z]:\\'
        checkout='GITHUB_WORKSPACE|RUNNER_WORKSPACE'
        arguments='ArgumentList|Arguments|\$args\b|PSBoundParameters'
        executable='\.exe\b|ctest\b'
        task_cli='schtasks'
        scheduler_api='Schedule\.Service'
        script_reference='\.ps1\b'
        environment='\$env:'
        launch='Start-Process|Process\]::Start|\.Start\('
        request='request|inbox|queue|pending'
        reply='response|receipt|result|outbox'
        json='Json'
        file_write='Set-Content|Out-File|WriteAll|Move-Item|\.Move\('
        file_read='Get-Content|ReadAll|Test-Path|\.Exists\('
        wait='Wait-|WaitFor|Start-Sleep|Thread\]::Sleep'
        timeout='timeout|deadline|AddMinutes|AddSeconds|Elapsed'
        revision='commit|revision|GITHUB_SHA|rev-parse'
        run_id='GITHUB_RUN_ID|runId|runNumber|GITHUB_RUN_NUMBER'
        attempt='attempt'
        digest='Get-FileHash|SHA256|SHA-256'
        status='exitCode|LASTEXITCODE|passed|failed|success'
        cleanup='Remove-Item|\.Delete\(|cleanup|Stop-Process'
    }
    $facts = @{}
    $nodes = $tree.FindAll({param($n) $true},$true)
    foreach ($node in $nodes) {
        $line = $node.Extent.StartLineNumber
        $kind = $node.GetType().Name
        $labels = switch ($kind) {
            'ParamBlockAst' { 'parameters' }
            'FunctionDefinitionAst' { 'function_definition' }
            'WhileStatementAst' { 'loop' }
            'DoUntilStatementAst' { 'loop' }
            'TryStatementAst' { if ($node.Finally) { $facts['finally_block'] = [int]$node.Finally.Extent.StartLineNumber } }
            'ThrowStatementAst' { 'throw' }
            'CommandAst' {
                if (!$node.GetCommandName()) { 'dynamic_command' }
                switch ($node.GetCommandName()) {
                    'Get-ScheduledTask' { 'lookup_command' }
                    'Start-ScheduledTask' { 'start_command' }
                    'Register-ScheduledTask' { 'register_command' }
                    'Unregister-ScheduledTask' { 'unregister_command' }
                    'Start-Process' { 'process_command' }
                }
            }
            'BinaryExpressionAst' {
                if ($node.Operator.ToString() -match '^(I|C)?(eq|ne|match|notmatch)$') { 'comparison' }
            }
        }
        if ($kind -in 'VariableExpressionAst','StringConstantExpressionAst','ExpandableStringExpressionAst',
                       'CommandParameterAst','TypeExpressionAst','MemberExpressionAst','InvokeMemberExpressionAst') {
            $text = $node.Extent.Text
            if ($text.Length -le 2048) {
                foreach ($key in $patterns.Keys) {
                    if ($text -match $patterns[$key]) { $labels = @($labels) + $key }
                }
            }
        }
        foreach ($label in $labels) {
            if ($label -and (!$facts.ContainsKey($label) -or $line -lt $facts[$label])) {
                $facts[$label] = [int]$line
            }
        }
    }
    foreach ($key in ($facts.Keys | Sort-Object { $facts[$_] }, { $_ })) {
        'STATIC {0} L{1}' -f $key,$facts[$key]
    }
}

function Read-Launcher {
    $path = 'C:\'
    foreach ($part in 'DevTools','NearCastCI','RxDesktopTests','Invoke-NearCastRxDesktopTests.ps1') {
        $path = [IO.Path]::Combine($path,$part)
        $attributes = [IO.File]::GetAttributes($path)
        if ($attributes -band [IO.FileAttributes]::ReparsePoint -or
            $attributes -band [IO.FileAttributes]::Device -or
            [bool]($attributes -band [IO.FileAttributes]::Directory) -ne ($part -notlike '*.ps1')) {
            throw 'invalid'
        }
    }
    $stream = [IO.File]::Open($path,'Open','Read','Read')
    try {
        if ($stream.Length -lt 1 -or $stream.Length -gt 262144) { throw 'size' }
        $reader = [IO.StreamReader]::new($stream,[Text.UTF8Encoding]::new($false,$true),$true)
        try { return $reader.ReadToEnd() } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
}

$failure = 'HOST_REJECTED'
try {
    if ($env:GITHUB_JOB -cne 'inspect' -or $env:RUNNER_NAME -cne 'windows-ci-01' -or
        $env:COMPUTERNAME -ine 'DESKTOP-K2JOAVI') { throw 'host' }
    $failure = 'READ_REJECTED'
    $source = Read-Launcher
    $failure = 'PARSE_REJECTED'
    $facts = @(Get-HandoffFacts $source)
    if (!$facts.Count) { throw 'empty' }
    Write-Host 'STATIC indicators only, first source lines'
    foreach ($fact in $facts) { Write-Host $fact }
} catch {
    Write-Host $failure
    exit 1
}
