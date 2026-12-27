"""Only PR Mac diagnostics. Never overwrite or re-send after ambiguous finalization."""
import hashlib
import io
import json
import os
from pathlib import Path
import re
import secrets
import subprocess
import sys
import zipfile

from tools.ci.web_handoff import fetch, LIMIT


def inputs(source):
    root = source.parent if source.is_file() else source
    paths = [source] if source.is_file() else list(root.rglob('*'))
    if source.is_symlink() or any(p.is_symlink() for p in paths):
        raise ValueError('Evidence cannot contain links')
    data = {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in paths if p.is_file() and not any(x.startswith('.') for x in p.relative_to(root).parts)}
    if not data:
        raise ValueError('Empty evidence')
    return data


def live(get, env):
    run = env['GITHUB_RUN_ID']
    attempt = int(env['GITHUB_RUN_ATTEMPT'])
    source = get(f'runs/{run}')
    if (str(source['id']) != run or source['status'] not in ('in_progress', 'queued') or source['run_attempt'] != attempt
            or source['event'] != 'pull_request' or source['head_sha'] != env['PR_HEAD']
            or source['path'] != '.github/workflows/pr-gate.yml'):
        raise ValueError('Wrong evidence run')
    page = get(f'runs/{run}/attempts/{attempt}/jobs?per_page=100')
    if page['total_count'] != len(page['jobs']):
        raise ValueError('Truncated jobs')
    job, = [j for j in page['jobs'] if j['name'] in ('headless / Hosted Mac verification',
            'mac_bundle / Hosted Mac verification') and j['status'] == 'in_progress']
    if (job['runner_name'] != env['RUNNER_NAME'] or job['runner_id'] <= 0 or job['labels'] != ['macos-15']
            or job['run_attempt'] != attempt or job['head_sha'] != source['head_sha'] or str(job['run_id']) != run):
        raise ValueError('Wrong evidence producer')
    return job['id']


def recover(get, env, files, key):
    run = env['GITHUB_RUN_ID']
    def lookup():
        page = get(f'runs/{run}/artifacts?per_page=100')
        if page['total_count'] != len(page['artifacts']):
            raise ValueError('Truncated inventory')
        item, = [a for a in page['artifacts'] if a['name'] == key]
        if (item['expired'] or item['id'] <= 0 or str(item['workflow_run']['id']) != run
                or item['workflow_run']['head_sha'] != env['PR_HEAD']):
            raise ValueError('Invalid evidence identity')
        return item['id'], item['digest'], item['size_in_bytes']
    before = lookup()
    ident, digest, size = before
    raw = get(f'artifacts/{ident}/zip')
    if size != len(raw) or digest != 'sha256:' + hashlib.sha256(raw).hexdigest():
        raise ValueError('Invalid evidence digest')
    with zipfile.ZipFile(io.BytesIO(raw)) as archive:
        entries = archive.infolist()
        if (len(entries) != len(files) or sum(e.file_size for e in entries) > LIMIT
                or {e.filename: hashlib.sha256(archive.read(e)).hexdigest() for e in entries} != files):
            raise ValueError('Different producer content')
    if before != lookup():
        raise ValueError('Evidence replaced during readback')
    return str(ident), digest[7:]


def main(mode, env):
    job = live(fetch, env)
    sha, tree = subprocess.check_output(['git', 'rev-parse', 'HEAD', 'HEAD^{tree}'], text=True).split()
    if sha != env['GITHUB_SHA']:
        raise ValueError('Incorrect checkout')
    files = inputs(Path(env['SOURCE']))
    binding = [env['NAME'], env['GITHUB_RUN_ID'], env['GITHUB_RUN_ATTEMPT'], job, sha, tree, files]
    prefix = env['NAME'] + '-' + hashlib.sha256(json.dumps(binding, sort_keys=True).encode()).hexdigest() + '-'
    with open(env['GITHUB_OUTPUT'], 'a') as out:
        if mode == 'bind':
            print('key=' + prefix + secrets.token_hex(16), file=out)
            return
        key = env['KEY']
        if mode != 'resolve' or not re.fullmatch(re.escape(prefix) + '[a-f0-9]{32}', key):
            raise ValueError('Wrong upload or changed input')
        if env['OUTCOME'] not in ('success', 'failure'):
            raise ValueError('Transfer did not run')
        if (env['OUTCOME'] == 'success' and re.fullmatch('[1-9][0-9]*', env['ACK'])
                and re.fullmatch('[0-9a-f]{64}', env['DIGEST'])):
            print('id=' + env['ACK'], file=out)
            return
        ident, digest = recover(fetch, env, files, key)
        if (live(fetch, env) != job or env['ACK'] not in ('', ident) or env['DIGEST'] not in ('', digest)):
            raise ValueError('Inconsistent acknowledgement')
        print('id=' + ident, file=out)
        print(f'Checked artifact {ident} from job {job}, SHA-256 {digest}')


if __name__ == '__main__':
    main(sys.argv[1], os.environ)
