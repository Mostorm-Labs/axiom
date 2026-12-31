"""The only positive-Build desktop producer. Also loaded under python -I."""
import json
import re


def automatic(e):
    """Check a workflow-authenticated CI-01 admission without a policy API."""
    repo = 'Mostorm-Labs/axiom'
    ref, sha = e.get('GITHUB_REF', ''), e.get('GITHUB_SHA', '')
    run, build, attempt = e.get('GITHUB_RUN_ID', ''), e.get('GITHUB_RUN_NUMBER', ''), e.get('GITHUB_RUN_ATTEMPT', '')
    actor, actor_id = e.get('GITHUB_ACTOR', ''), e.get('GITHUB_ACTOR_ID', '')
    try:
        proof = json.loads(e.get('AXIOM_ADMISSION_PROOF', ''))
        return bool(
            e.get('AXIOM_AUTO_WINDOWS') == 'true' and e.get('GITHUB_EVENT_NAME') in ('push', 'workflow_dispatch')
            and re.fullmatch(r'refs/tags/v(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}(?:-rc\.[1-9][0-9]*)?', ref)
            and ('-rc.' not in ref or (e.get('GITHUB_EVENT_NAME') == 'push' and attempt == '1'))
            and re.fullmatch('[0-9a-f]{40}', sha) and re.fullmatch('[0-9a-f]{40}', e.get('CONTROL_SHA', ''))
            and re.fullmatch('[1-9][0-9]*', run) and re.fullmatch('[1-9][0-9]*', build) and re.fullmatch('[1-9][0-9]*', attempt)
            and re.fullmatch('[1-9][0-9]*', actor_id)
            and re.fullmatch(r'[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?', actor)
            and re.fullmatch(r'[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?', e.get('GITHUB_TRIGGERING_ACTOR', ''))
            and re.fullmatch('age1[a-z0-9]{58}', e.get('WINDOWS_RECIPIENT', ''))
            and isinstance(proof, dict)
            and all(type(proof.get(key)) is int for key in ('run', 'attempt', 'build'))
            and proof == dict(run=int(run), attempt=int(attempt), sha=sha, ref=ref, build=int(build))
            and all(e.get(k) == v for k, v in dict(
                GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY=repo,
                GITHUB_WORKFLOW_REF=repo+'/.github/workflows/sdk-preview-release.yml@'+ref,
                GITHUB_WORKFLOW_SHA=sha, CONTROL_REF=repo+'/.github/workflows/sdk-execute.yml@refs/heads/main',
                GITHUB_JOB='build-windows', CI01_ADMITTED=run+'/'+sha,
                PARENT_RUN=run, AXIOM_BUILD_NUMBER=build, DELIVER='true', PORTABLE='true',
                MANUAL_RELEASE='true' if e.get('GITHUB_EVENT_NAME') == 'workflow_dispatch' else 'false',
                RUNNER_NAME='windows-ci-01', RUNNER_ENVIRONMENT='self-hosted',
                RUNNER_OS='Windows', RUNNER_ARCH='X64').items()))
    except (ValueError, TypeError):
        return False


def release(e):
    if e.get('AXIOM_AUTO_WINDOWS') == 'true':
        return automatic(e)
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
