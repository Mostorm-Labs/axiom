"""Only the protected producer and the input-free main rehearsal may sign."""
import re


def rehearsal(e):
    return (e.get('GITHUB_EVENT_NAME') == 'workflow_dispatch'
            and e.get('GITHUB_REF') == 'refs/heads/main'
            and e.get('GITHUB_WORKFLOW_REF') == 'Mostorm-Labs/axiom/.github/workflows/windows-ci01.yml@refs/heads/main'
            and e.get('GITHUB_WORKFLOW_SHA') == e.get('GITHUB_SHA')
            and re.fullmatch('[a-f0-9]{40}', e.get('GITHUB_SHA', ''))
            and e.get('GITHUB_ACTOR') == 'luckievan' and e.get('AXIOM_BUILD_NUMBER') == '0'
            and e.get('GITHUB_JOB') == 'rehearse' and e.get('DELIVER') == 'false'
            and not e.get('AXIOM_RECIPIENT'))


def qualified(e):
    ref = e.get('GITHUB_REF', '')
    release = (e.get('GITHUB_EVENT_NAME') == 'push' and e.get('GITHUB_JOB') == 'build-windows'
               and re.fullmatch(r'refs/tags/v\d+\.\d+\.\d+', ref) and ref != 'refs/tags/v2.10.12'
               and e.get('GITHUB_WORKFLOW_REF') == 'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@' + ref
               and e.get('AXIOM_BUILD_NUMBER') == e.get('GITHUB_RUN_NUMBER'))
    return bool(((release and e.get('GITHUB_REF_PROTECTED') == 'true') or rehearsal(e))
                and e.get('GITHUB_REPOSITORY_ID') == '1306396623'
                and e.get('GITHUB_REPOSITORY') == 'Mostorm-Labs/axiom'
                and e.get('GITHUB_RUN_ATTEMPT') == '1'
                and e.get('RUNNER_ENVIRONMENT') == 'self-hosted'
                and e.get('RUNNER_NAME') == 'windows-ci-01'
                and e.get('RUNNER_OS') == 'Windows' and e.get('RUNNER_ARCH') == 'X64')
