"""Validate the local producer before staging a protected encrypted packet."""
import json
import re


def automatic(e):
    """Check a workflow-authenticated CI-03 producer identity."""
    repo = 'Mostorm-Labs/axiom'
    sha, ref = e.get('GITHUB_SHA', ''), e.get('GITHUB_REF', '')
    run, build, attempt = e.get('GITHUB_RUN_ID', ''), e.get('GITHUB_RUN_NUMBER', ''), e.get('GITHUB_RUN_ATTEMPT', '')
    actor, actor_id = e.get('GITHUB_ACTOR', ''), e.get('GITHUB_ACTOR_ID', '')
    try:
        proof = json.loads(e.get('AXIOM_ADMISSION_PROOF', ''))
        return bool(
            e.get('AXIOM_AUTO_APPLE') == 'true' and e.get('GITHUB_EVENT_NAME') in ('push', 'workflow_dispatch')
            and re.fullmatch(r'refs/tags/v(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}(?:-rc\.[1-9][0-9]*)?', ref)
            and ('-rc.' not in ref or (e.get('GITHUB_EVENT_NAME') == 'push' and attempt == '1'))
            and re.fullmatch('[0-9a-f]{40}', sha) and re.fullmatch('[0-9a-f]{40}', e.get('CONTROL_SHA', ''))
            and re.fullmatch('[0-9a-f]{40}', e.get('AXIOM_NATIVE_TREE', ''))
            and re.fullmatch('[1-9][0-9]*', run) and re.fullmatch('[1-9][0-9]*', build) and re.fullmatch('[1-9][0-9]*', attempt)
            and re.fullmatch('[1-9][0-9]*', actor_id)
            and re.fullmatch(r'[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?', actor)
            and re.fullmatch(r'[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?', e.get('GITHUB_TRIGGERING_ACTOR', ''))
            and re.fullmatch('age1[a-z0-9]{58}', e.get('AXIOM_RECIPIENT', ''))
            and not e.get('AXIOM_STORE_TOKEN') and isinstance(proof, dict)
            and all(type(proof.get(key)) is int for key in ('run', 'attempt', 'build'))
            and proof == dict(run=int(run), attempt=int(attempt), sha=sha, ref=ref, build=int(build))
            and all(e.get(k) == v for k, v in dict(
                GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY=repo,
                GITHUB_WORKFLOW_REF=repo+'/.github/workflows/sdk-preview-release.yml@'+ref,
                GITHUB_WORKFLOW_SHA=sha, CONTROL_REF=repo+'/.github/workflows/rn-execute.yml@refs/heads/main',
                GITHUB_JOB='native', AXIOM_BUILD_NUMBER=build,
                DELIVER='true', PORTABLE='true', AXIOM_RELEASE_MAC_ID='666', AXIOM_MAC_SCOPE='03',
                RUNNER_NAME='mac-ci-arm64-03-Gin', RUNNER_ENVIRONMENT='self-hosted',
                RUNNER_OS='macOS', RUNNER_ARCH='ARM64').items()))
    except (ValueError, TypeError):
        return False


def release(e):
    if e.get('AXIOM_AUTO_APPLE') == 'true':
        return automatic(e)
    return _source(e, False)


def manual(e):
    return _source(e, True)


def _source(e, dispatch):
    repo = 'Mostorm-Labs/axiom'
    sha = e.get('GITHUB_SHA', '')
    ref = e.get('GITHUB_REF', '')
    build = e.get('GITHUB_RUN_NUMBER', '')
    run = e.get('GITHUB_RUN_ID', '')
    identity = e.get('AXIOM_RELEASE_MAC_ID')
    hosts = {'490': 'mac-ci-arm64-02', '666': 'mac-ci-arm64-03-Gin'}
    return bool(identity in hosts and e.get('AXIOM_MAC_SCOPE') in (
                    'pool', {'490': '02', '666': '03'}[identity])
                and ((dispatch and ref == 'refs/heads/main') or re.fullmatch(r'refs/tags/v[0-9]+\.[0-9]+\.[0-9]+', ref))
                and re.fullmatch('[0-9a-f]{40}', sha)
                and re.fullmatch('[1-9][0-9]*', build) and re.fullmatch('[1-9][0-9]*', run)
                and re.fullmatch('age1[a-z0-9]{58}', e.get('AXIOM_RECIPIENT', ''))
                and not e.get('AXIOM_STORE_TOKEN')
                and (not dispatch or e.get('AXIOM_MANUAL_REVIEW') == sha)
                and all(e.get(k) == v for k, v in dict(
                    GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY=repo,
                    GITHUB_ACTOR='luckievan', GITHUB_ACTOR_ID='136231429', GITHUB_TRIGGERING_ACTOR='luckievan',
                    GITHUB_WORKFLOW_REF=repo+'/.github/workflows/sdk-preview-release.yml@'+ref,
                    GITHUB_WORKFLOW_SHA=sha, CONTROL_SHA=sha, GITHUB_REF_PROTECTED='true',
                    GITHUB_EVENT_NAME='workflow_dispatch' if dispatch else 'push', GITHUB_JOB='native', GITHUB_RUN_ATTEMPT='1',
                    AXIOM_BUILD_NUMBER=build, DELIVER='true', PORTABLE='true',
                    RUNNER_NAME=hosts[identity], RUNNER_ENVIRONMENT='self-hosted',
                    RUNNER_OS='macOS', RUNNER_ARCH='ARM64').items()))
