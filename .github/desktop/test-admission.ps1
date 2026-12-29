# Synthetic objects only. No network, git, scheduler or desktop calls.
$ErrorActionPreference = 'Stop'
$expected = 'a'*40
$review = 'luckievan/ci01-preinstalled'
$env:GITHUB_SHA = $env:GITHUB_WORKFLOW_SHA = $expected
$env:GITHUB_RUN_ID = '123'
$env:GITHUB_RUN_ATTEMPT = '1'
function git { if ($case -eq 'checkout') { return 'wrong' }; return $expected }
function Invoke-RestMethod([switch]$UseBasicParsing,$Uri,$Headers,$TimeoutSec,$MaximumRedirection,$UserAgent,$WarningAction) {
    $fixture = @{head_sha=$expected; head_repository=@{id=1306396623}; head_branch=$ref
        event='workflow_dispatch'; run_attempt=1; id=123; status='in_progress'
        actor=@{id=136231429}; triggering_actor=@{id=136231429}; path='.github/workflows/windows-ci01.yml'}
    if ($case -eq 'actor') { $fixture.actor.id = 1 }
    if ($case -eq 'automatic') { $fixture.event = 'pull_request' }
    switch -Wildcard ($Uri) {
        '*/actions/runs/123' { return $fixture }
        '*/actions/workflows/*' {
            $fixture.id = 122
            $fixture.conclusion = 'success'
            if ($case -eq 'other-build') { $fixture.head_sha = 'old' }
            return @{workflow_runs=@($fixture)}
        }
        '*/122/jobs' {
            $step = @{name='Install or verify the fixed desktop endpoint';conclusion='success'}
            if ($case -eq 'unverified') { $step.conclusion = 'skipped' }
            return @{jobs=@(@{name='deploy';conclusion='success';runner_name='windows-ci-01';steps=@($step)})}
        }
        '*/pulls/288' {
            $pr = @{state='open';draft=$false;base=@{ref='main';repo=@{id=1306396623}}
                head=@{ref=$review;sha=$expected;repo=@{id=1306396623}}}
            if ($case -eq 'fork') { $pr.head.repo.id = 2 }
            if ($case -eq 'closed') { $pr.state = 'closed' }
            if ($case -eq 'stale') { $pr.head.sha = 'old' }
            return $pr
        }
        '*/git/ref/heads/*' {
            if ($case -eq 'moved') { throw 'private sentinel' }
            return @{object=@{sha=$expected}}
        }
        default { throw 'Unexpected API' }
    }
}
foreach ($case in 'startup','main-startup','diagnostic','main-diagnostic','main','main-deploy','deploy','rehearse','actor','automatic','fork','closed','stale','pin','checkout','other-build','unverified','moved','other') {
    $ref = if ($case -like 'main*') { 'main' } elseif ($case -eq 'other') { 'other' } else { $review }
    $env:GITHUB_REF = "refs/heads/$ref"
    $env:GITHUB_JOB = if ($case -like '*startup') { 'startup' } elseif ($case -like '*diagnostic') { 'diagnostic' } elseif ($case -like '*deploy') { 'deploy' } else { 'rehearse' }
    $env:EXPECTED_SHA = if ($case -in 'main','pin') { '' } else { $expected }
    $env:ADMISSION_TOKEN = 'mock'
    $ok = $true
    try { & "$PSScriptRoot/admission.ps1" } catch {
        if ($_.Exception.Message -notlike 'CI-01 run,*') { throw }
        $ok = $false
    }
    if ($ok -ne ($case -in 'startup','diagnostic','main','main-deploy','deploy','rehearse')) { throw "Admission $case" }
}

# Live tag and reviewed control must still agree immediately before signing.
$env:GITHUB_JOB = 'build-windows'
$env:GITHUB_REF = 'refs/tags/v9.8.7'
$env:GITHUB_REF_PROTECTED = 'true'
$env:CONTROL_SHA = $expected
$env:AXIOM_BUILD_NUMBER = '77'
function Invoke-RestMethod([switch]$UseBasicParsing,$Uri,$Headers,$TimeoutSec,$MaximumRedirection,$UserAgent,$WarningAction) {
    switch -Wildcard ($Uri) {
        '*/actions/runs/123' {
            $release = @{head_sha=$expected; repository=@{id=1306396623}; head_repository=@{id=1306396623}
                head_branch='v9.8.7'; event=$env:GITHUB_EVENT_NAME; run_attempt=1; run_number=77; id=123
                status='in_progress'; actor=@{id=136231429}; triggering_actor=@{id=136231429}
                path='.github/workflows/sdk-preview-release.yml'}
            if ($case -eq 'other-run') { $release.run_number = 78 }
            if ($case -eq 'foreign') { $release.head_repository.id = 99 }
            if ($case -eq 'rerun') { $release.run_attempt = 2 }
            return $release
        }
        '*/git/ref/heads/main' {
            if ($case -eq 'stale-main') { return @{object=@{sha='old'}} }
            return @{object=@{sha=$expected}}
        }
        '*/commits/refs/tags/v9.8.7' {
            if ($case -eq 'stale-tag') { return @{sha='old'} }
            return @{sha=$expected}
        }
        default { throw 'Unexpected API' }
    }
}
foreach ($case in 'push','workflow_dispatch','pull_request','other-run','foreign','rerun','stale-main','stale-tag') {
    $env:GITHUB_EVENT_NAME = if ($case -in 'workflow_dispatch','pull_request') { $case } else { 'push' }
    $env:ADMISSION_TOKEN = 'mock'
    $ok = $true
    try { & "$PSScriptRoot/admission.ps1" } catch { $ok = $false }
    if ($ok -ne ($case -in 'push','workflow_dispatch')) { throw "Release admission $case" }
}

# Exercise production-sized run IDs and JSON objects, never real network calls.
$env:GITHUB_RUN_ID = '51000000123'
$env:GITHUB_EVENT_NAME = 'push'
function Invoke-RestMethod([switch]$UseBasicParsing,$Uri,$Headers,$TimeoutSec,$MaximumRedirection,$UserAgent,$WarningAction) {
    switch -Wildcard ($Uri) {
        '*/actions/runs/51000000123' {
            $stageName = 'run'
            $item = @{head_sha=$expected; repository=@{id=1306396623}; head_repository=@{id=1306396623}
                head_branch='v9.8.7'; event='push'; run_attempt=1; run_number=77; id=51000000123L
                status='in_progress'; actor=@{id=136231429}; triggering_actor=@{id=136231429}
                path='.github/workflows/sdk-preview-release.yml'}
            if ($case -eq 'actor-array') { $item.actor.id = @(136231429) }
            if ($case -eq 'run-mismatch') { $item.status = 'completed' }
        }
        '*/git/ref/heads/main' {
            $stageName = 'main'
            $item = @{object=@{type='commit';sha=$expected}}
            if ($case -eq 'main-mismatch') { $item.object.sha = 'b'*40 }
        }
        '*/commits/refs/tags/v9.8.7' {
            # The commits endpoint peels an annotated tag to its commit.
            $stageName = 'tag'
            $item = @{sha=$expected;commit=@{tree=@{sha='b'*40}}}
            if ($case -eq 'tag-mismatch') { $item.sha = 'c'*40 }
        }
        default { throw 'Unexpected API' }
    }
    if ($case -eq "$stageName-unavailable") { throw 'synthetic-private-marker' }
    if ($case -eq "$stageName-error") { $item = @{message='synthetic-private-marker'} }
    if ($case -eq "$stageName-array") { return ,@($item) }
    if ($case -eq 'tag-empty' -and $stageName -eq 'tag') { $item.sha = @() }
    return ($item | ConvertTo-Json -Depth 6 | ConvertFrom-Json)
}
$cases = @{success='';'actor-array'='run-match';'tag-empty'='tag-match';context='context';checkout='checkout';control='release-context'}
foreach ($endpoint in 'run','main','tag') {
    $cases["$endpoint-unavailable"] = "$endpoint-read"
    $cases["$endpoint-array"] = "$endpoint-match"
    $cases["$endpoint-error"] = "$endpoint-match"
    $cases["$endpoint-mismatch"] = "$endpoint-match"
}
foreach ($case in $cases.Keys) {
    $env:ADMISSION_TOKEN = 'mock'
    $env:GITHUB_RUN_ATTEMPT = if ($case -eq 'context') { '2' } else { '1' }
    $env:CONTROL_SHA = if ($case -eq 'control') { 'bad' } else { $expected }
    $admitted = $false
    $failure = ''
    try {
        & "$PSScriptRoot/admission.ps1"
        $admitted = $true
    } catch { $failure = $_.Exception.Message }
    if ($admitted -ne ($case -eq 'success') -or (!$admitted -and $failure -cne "CI-01 admission failed: $($cases[$case])")) {
        throw "Unexpected synthetic admission result: $case"
    }
}
