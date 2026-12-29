# Fixed API endpoints only. No token is passed to git, builds or desktop processes.
$ErrorActionPreference = 'Stop'
$branch = 'luckievan/ci01-preinstalled'
$token = $env:ADMISSION_TOKEN
Remove-Item Env:ADMISSION_TOKEN
function Read-Api($path) {
    # Preserve JSON arrays as arrays so a singleton cannot pass as an object.
    return ,(Invoke-RestMethod -UseBasicParsing -Uri "https://api.github.com/repos/Mostorm-Labs/axiom/$path" -Headers @{
        Authorization="Bearer $token"
    } -UserAgent 'axiom-ci01' -TimeoutSec 20 -MaximumRedirection 0 -WarningAction SilentlyContinue)
}
function Test-TrustedRun($item) {
    return ($item.head_sha -ceq $sha -and $item.head_repository.id -eq 1306396623 -and
        $item.event -ceq 'workflow_dispatch' -and $item.run_attempt -eq 1 -and
        $item.actor.id -eq 136231429 -and $item.triggering_actor.id -eq 136231429 -and
        $item.path -ceq '.github/workflows/windows-ci01.yml')
}
function Test-Deployment {
    $history = Read-Api "actions/workflows/windows-ci01.yml/runs?event=workflow_dispatch&head_sha=$sha"
    foreach ($prior in $history.workflow_runs) {
        if ($prior.id -ge [long]$env:GITHUB_RUN_ID -or $prior.head_branch -cne $branch) { continue }
        $jobs = (Read-Api "actions/runs/$($prior.id)/jobs").jobs
        $deploy = @($jobs | Where-Object { $_.name -ceq 'deploy' -and $_.conclusion -ne 'skipped' })
        if (!$deploy.Count) { continue }
        return ((Test-TrustedRun $prior) -and $prior.conclusion -eq 'success' -and $deploy.Count -eq 1 -and
            $deploy[0].runner_name -ceq 'windows-ci-01' -and $deploy[0].conclusion -eq 'success' -and
            @($deploy[0].steps | Where-Object {
                $_.name -ceq 'Install or verify the fixed desktop endpoint' -and $_.conclusion -eq 'success'
            }).Count -eq 1)
    }
    return $false
}
function Assert-Admission {
    $script:stage = 'context'
    $sha = $env:GITHUB_SHA
    $job = $env:GITHUB_JOB
    if ($sha -cnotmatch '^[0-9a-f]{40}$' -or $env:GITHUB_WORKFLOW_SHA -cne $sha -or
        $env:GITHUB_RUN_ID -cnotmatch '^[1-9][0-9]*$' -or $env:GITHUB_RUN_ATTEMPT -cne '1' -or
        $job -cnotin 'deploy','rehearse','diagnostic','startup','build-windows') { throw 'Checkout' }
    $script:stage = 'checkout'
    $checkout = git rev-parse HEAD 2>$null
    if ($checkout -isnot [string] -or $checkout -cne $sha) { throw 'Checkout' }
    $script:stage = 'run-read'
    $run = Read-Api "actions/runs/$env:GITHUB_RUN_ID"
    $script:stage = 'standalone'
    if ($job -ceq 'build-windows') {
        $script:stage = 'release-context'
        if ($env:GITHUB_REF -cnotmatch '^refs/tags/v[0-9]+\.[0-9]+\.[0-9]+$' -or
            $env:CONTROL_SHA -cne $sha -or $env:GITHUB_REF_PROTECTED -cne 'true') { throw 'Release' }
        $script:stage = 'run-match'
        if ($run -is [array] -or $run.message) { throw 'Release' }
        foreach ($value in $run.repository.id, $run.head_repository.id, $run.actor.id, $run.triggering_actor.id,
                            $run.id, $run.run_attempt, $run.run_number) {
            if ($value -isnot [int] -and $value -isnot [long]) { throw 'Release' }
        }
        if ($run.head_branch -isnot [string] -or $run.path -isnot [string] -or $run.path -cne '.github/workflows/sdk-preview-release.yml' -or
            $run.head_sha -isnot [string] -or $run.head_sha -cne $sha -or $run.repository.id -ne 1306396623 -or $run.head_repository.id -ne 1306396623 -or
            $run.actor.id -ne 136231429 -or $run.triggering_actor.id -ne 136231429 -or
            "$($run.id)" -cne $env:GITHUB_RUN_ID -or $run.run_attempt -ne 1 -or $run.status -isnot [string] -or $run.status -cne 'in_progress' -or
            "refs/tags/$($run.head_branch)" -cne $env:GITHUB_REF -or $run.event -isnot [string] -or $run.event -cne $env:GITHUB_EVENT_NAME -or
            $run.event -cnotin 'push','workflow_dispatch' -or "$($run.run_number)" -cne $env:AXIOM_BUILD_NUMBER) { throw 'Release' }
        $script:stage = 'main-read'
        $main = Read-Api 'git/ref/heads/main'
        $script:stage = 'main-match'
        if ($main -is [array] -or $main.message -or $main.object.sha -isnot [string] -or $main.object.sha -cne $sha) { throw 'Release' }
        $script:stage = 'tag-read'
        $tagCommit = Read-Api "commits/$env:GITHUB_REF"
        $script:stage = 'tag-match'
        if ($tagCommit -is [array] -or $tagCommit.message -or $tagCommit.sha -isnot [string] -or $tagCommit.sha -cne $sha) { throw 'Release' }
        return
    }
    if (!(Test-TrustedRun $run) -or "$($run.id)" -cne $env:GITHUB_RUN_ID -or
        $run.status -cne 'in_progress' -or $env:GITHUB_REF -cne "refs/heads/$($run.head_branch)") { throw 'Run' }
    if ($run.head_branch -ceq $branch) {
        if ($env:EXPECTED_SHA -cne $sha) { throw 'Pin' }
        if ($job -eq 'rehearse' -and !(Test-Deployment)) { throw 'Acceptance' }
        $pr = Read-Api 'pulls/288'
        if ($pr.state -cne 'open' -or $pr.draft -ne $false -or $pr.base.ref -cne 'main' -or
            $pr.base.repo.id -ne 1306396623 -or $pr.head.repo.id -ne 1306396623 -or
            $pr.head.ref -cne $branch -or $pr.head.sha -cne $sha) { throw 'PR' }
    } elseif ($job -in 'diagnostic','startup' -or $run.head_branch -cne 'main' -or ($job -eq 'deploy' -and $env:EXPECTED_SHA -cne $sha) -or
              ($job -eq 'rehearse' -and $env:EXPECTED_SHA)) { throw 'Scope' }
    if ((Read-Api "git/ref/heads/$($run.head_branch)").object.sha -cne $sha) { throw 'Stale' }
}
try { Assert-Admission } catch {
    if ($env:GITHUB_JOB -ceq 'build-windows') { throw "CI-01 admission failed: $script:stage" }
    throw 'CI-01 run, live ref, PR or deployment admission unavailable'
}
