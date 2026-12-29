"""The only positive-Build desktop producer. Also loaded under python -I."""
import re


def release(e):
    repo = 'Mostorm-Labs/axiom'
    ref = e.get('GITHUB_REF', '')
    sha = e.get('GITHUB_SHA', '')
    run = e.get('GITHUB_RUN_ID', '')
    build = e.get('GITHUB_RUN_NUMBER', '')
    event = e.get('GITHUB_EVENT_NAME')
    return bool(re.fullmatch(r'refs/tags/v[0-9]+\.[0-9]+\.[0-9]+', ref)
                and re.fullmatch('[0-9a-f]{40}', sha)
                and re.fullmatch('[1-9][0-9]*', run) and re.fullmatch('[1-9][0-9]*', build)
                and re.fullmatch('age1[a-z0-9]{58}', e.get('WINDOWS_RECIPIENT', ''))
                and event in ('push', 'workflow_dispatch')
                and all(e.get(k) == v for k, v in dict(
                    GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY=repo,
                    GITHUB_ACTOR='luckievan', GITHUB_ACTOR_ID='136231429', GITHUB_TRIGGERING_ACTOR='luckievan',
                    GITHUB_WORKFLOW_REF=repo+'/.github/workflows/sdk-preview-release.yml@'+ref,
                    GITHUB_WORKFLOW_SHA=sha, CONTROL_SHA=sha, GITHUB_REF_PROTECTED='true',
                    GITHUB_JOB='build-windows', GITHUB_RUN_ATTEMPT='1', CI01_ADMITTED=run+'/'+sha,
                    PARENT_RUN=run, AXIOM_BUILD_NUMBER=build, DELIVER='true', PORTABLE='true',
                    MANUAL_RELEASE='true' if event == 'workflow_dispatch' else 'false',
                    RUNNER_NAME='windows-ci-01', RUNNER_ENVIRONMENT='self-hosted',
                    RUNNER_OS='Windows', RUNNER_ARCH='X64').items()))
