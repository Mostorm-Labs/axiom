# Synthetic objects only. No network, git, scheduler or desktop calls.
$ErrorActionPreference = 'Stop'
$expected = 'a'*40
$review = 'luckievan/ci01-preinstalled'
$env:GITHUB_SHA = $env:GITHUB_WORKFLOW_SHA = $expected
$env:GITHUB_RUN_ID = '123'
$env:GITHUB_RUN_ATTEMPT = '1'
function git { if ($case -eq 'checkout') { return 'wrong' }; return $expected }
function Invoke-RestMethod($url,$Headers,$TimeoutSec,$MaximumRedirection) {
    $fixture = @{head_sha=$expected; head_repository=@{id=1306396623}; head_branch=$ref
        event='workflow_dispatch'; run_attempt=1; id=123; status='in_progress'
        actor=@{id=136231429}; triggering_actor=@{id=136231429}; path='.github/workflows/windows-ci01.yml'}
    if ($case -eq 'actor') { $fixture.actor.id = 1 }
    if ($case -eq 'automatic') { $fixture.event = 'pull_request' }
    switch -Wildcard ($url) {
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
