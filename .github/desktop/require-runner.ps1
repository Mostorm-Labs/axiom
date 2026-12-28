# The hosted exception is limited to a trusted full SDK job. Other callers
# (including main and the standalone desktop preflight) still require 02.
if ($env:GITHUB_RUN_ATTEMPT -cne '1' -or "$env:RUNNER_OS/$env:RUNNER_ARCH" -cne 'Windows/X64') {
    throw 'Unexpected desktop runner or attempt'
}
if ($env:RUNNER_NAME -ceq 'windows-ci-01' -and $env:RUNNER_ENVIRONMENT -ceq 'self-hosted') {
    python -c "from tools.release.ci01 import qualified; import os,sys; sys.exit(0 if qualified(os.environ) else 1)"
    if ($LASTEXITCODE) { throw 'Unexpected CI-01 source' }
    return
}
if ($env:PORTABLE -ceq 'true' -and !$env:AXIOM_RECIPIENT) {
    if ($env:RUNNER_ENVIRONMENT -cne 'github-hosted' -or $env:GITHUB_REPOSITORY_ID -cne '1306396623' -or
        $env:GITHUB_WORKFLOW_REF -cne "Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@$env:GITHUB_REF" -or
        $env:GITHUB_REF -cnotmatch '^refs/(heads/main|tags/v[0-9]+\.[0-9]+\.[0-9]+)$' -or
        $env:GITHUB_EVENT_NAME -cnotin 'push','workflow_dispatch' -or $env:DELIVER -cne 'true' -or
        $env:PARENT_RUN -cne $env:GITHUB_RUN_ID -or $env:AXIOM_BUILD_NUMBER -cne $env:GITHUB_RUN_NUMBER) {
        throw 'Unexpected hosted desktop source or build'
    }
} elseif ($env:RUNNER_NAME -cne 'windows-ci-02' -or $env:RUNNER_ENVIRONMENT -cne 'self-hosted') {
    throw 'Unexpected desktop host'
}
