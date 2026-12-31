"""Select an authenticated automatic mirror or the historical MosAPI path."""
import os
import re
from pathlib import Path

from tools.release import candidate_refs, github_read, mosapi, mosapi_auto, recovery_state


def select(environ, api):
    if environ.get('MOSAPI_ENABLED', '').lower() != 'true':
        return 'skip', ''
    event = environ.get('GITHUB_EVENT_NAME')
    if event == 'workflow_dispatch':
        tag = environ.get('TAG', '')
        if not re.fullmatch('v'+mosapi.wc.SEMVER, tag): raise ValueError('Invalid requested tag')
        requested = [environ.get(k, '') for k in ('ORIGINAL_RUN','ORIGINAL_ATTEMPT','PUBLISHER_RUN','PUBLISHER_ATTEMPT')]
        if any(requested):
            if not all(re.fullmatch('[1-9][0-9]*', value) for value in requested):
                raise ValueError('Incomplete exact MosAPI source')
            return 'automatic', tag
        return 'legacy', tag
    if event != 'workflow_run':
        raise ValueError('Unexpected MosAPI event')
    source, attempt, path = (environ.get(k, '') for k in ('SOURCE_RUN','SOURCE_ATTEMPT','SOURCE_PATH'))
    if (not re.fullmatch('[1-9][0-9]*', source) or not re.fullmatch('[1-9][0-9]*', attempt)
            or path not in ('.github/workflows/sdk-preview-release.yml', '.github/workflows/release-recovery.yml')):
        raise ValueError('Invalid MosAPI source')
    jobs = recovery_state.items(api, f'actions/runs/{source}/attempts/{attempt}/jobs', 'jobs')
    run = api(f'actions/runs/{source}/attempts/{attempt}')
    if run.get('id') != int(source) or run.get('run_attempt') != int(attempt) or run.get('path') != path:
        raise ValueError('MosAPI source identity changed')
    if path.endswith('/release-recovery.yml'):
        eligible = [j for j in jobs if j.get('name') == 'Resume same-batch publication']
        if len(eligible) > 1: raise ValueError('Ambiguous recovery job')
        if (run.get('status') != 'completed' or run.get('conclusion') != 'success'
                or not eligible or eligible[0].get('conclusion') != 'success'):
            return 'skip', ''
        origin, origin_attempt = mosapi_auto.recovered_source(int(source), int(attempt), api)
        original = api(f'actions/runs/{origin}/attempts/{origin_attempt}')
        tag = original.get('head_branch', '')
        if isinstance(tag,str) and tag.startswith('v') and '-rc.' in tag:
            tag = candidate_refs.public_name(tag)
        if not isinstance(tag, str) or not re.fullmatch('v'+mosapi.wc.SEMVER, tag):
            raise ValueError('Invalid recovered tag')
        return 'automatic', tag
    tag = run.get('head_branch', '')
    if isinstance(tag, str) and ('-rc.' in tag or tag.startswith('web-v')):
        return 'skip', ''
    if not isinstance(tag, str) or not re.fullmatch('v'+mosapi.wc.SEMVER, tag):
        raise ValueError('Invalid source tag')
    new = [j for j in jobs if j.get('name') == 'sdk / Publish verified GitHub release']
    if len(new) > 1: raise ValueError('Ambiguous automatic publisher')
    if new and new[0].get('conclusion') != 'skipped':
        if run.get('status') != 'completed' or run.get('conclusion') != 'success' or new[0].get('conclusion') != 'success':
            return 'skip', ''
        return 'automatic', tag
    old = [j for j in jobs if j.get('name') == 'sdk / publish' and j.get('conclusion') == 'success']
    if len(old) > 1: raise ValueError('Ambiguous historical publisher')
    return ('legacy', tag) if old else ('skip', '')


def main(environ):
    reader = github_read.GitHubRead(environ['GH_TOKEN'])
    mode, tag = select(environ, reader.api)
    if environ.get('GITHUB_OUTPUT'):
        with open(environ['GITHUB_OUTPUT'], 'a') as output:
            print('mode='+mode, file=output)
            print('tag='+tag, file=output)
    if environ.get('AXIOM_MOSAPI_SELECT_ONLY') == 'true':
        return
    if mode == 'skip':
        print('No eligible completed publication to mirror')
    elif mode == 'automatic':
        mosapi_auto.main(environ)
    else:
        mosapi.main('verify')


if __name__ == '__main__':
    import sys
    try:
        main(os.environ)
    except Exception:
        sys.exit('MosAPI source verification failed; no delivery was attempted')
