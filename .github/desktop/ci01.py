"""Separate the protected release and disposable Build 0 scopes."""
import re


def qualified(e):
    if e.get('GITHUB_JOB') == 'build-windows':
        from pathlib import Path
        import runpy
        policy = Path(__file__).resolve().parents[2] / 'tools/release/windows_source.py'
        return runpy.run_path(str(policy))['release'](e)
    return _qualified(e, 'rehearse')


def diagnostic(e):
    return e.get('GITHUB_REF') == 'refs/heads/luckievan/ci01-preinstalled' and _qualified(e, 'diagnostic')


def _qualified(e, job):
    run = e.get('GITHUB_RUN_ID', '')
    sha = e.get('GITHUB_SHA', '')
    ref = e.get('GITHUB_REF')
    if ref == 'refs/heads/luckievan/ci01-preinstalled':
        if e.get('EXPECTED_SHA') != sha or e.get('CI01_ADMITTED') != run + '/' + sha:
            return False
    elif ref != 'refs/heads/main' or e.get('EXPECTED_SHA'):
        return False
    return bool(re.fullmatch('[0-9a-f]{40}', sha) and re.fullmatch('[1-9][0-9]*', run)
                and not e.get('AXIOM_RECIPIENT') and all(e.get(k) == v for k, v in dict(
                    GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY='Mostorm-Labs/axiom',
                    GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_ACTOR='luckievan',
                    GITHUB_TRIGGERING_ACTOR='luckievan', GITHUB_REF=ref,
                    GITHUB_WORKFLOW_REF='Mostorm-Labs/axiom/.github/workflows/windows-ci01.yml@' + ref,
                    GITHUB_WORKFLOW_SHA=sha, GITHUB_JOB=job, GITHUB_RUN_ATTEMPT='1',
                    PARENT_RUN=run, AXIOM_BUILD_NUMBER='0', DELIVER='false',
                    RUNNER_NAME='windows-ci-01', RUNNER_ENVIRONMENT='self-hosted',
                    RUNNER_OS='Windows', RUNNER_ARCH='X64').items()))


if __name__ == '__main__':
    import os
    raise SystemExit(0 if qualified(os.environ) else 1)
