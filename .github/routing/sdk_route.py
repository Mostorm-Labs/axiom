"""One isolated, read-only validation run per queue attempt. Never rerun a build."""
from datetime import datetime
import json
import os
import time
import urllib.error
import urllib.request

REPO = 'Mostorm-Labs/axiom'
WORKFLOW = 'rn-sdk-release.yml'
MACS = {490: 'mac-ci-arm64-02', 666: 'mac-ci-arm64-03-Gin'}
WIN = (464, 'windows-ci-01', 'windows-build-signing')
QUEUE_SECONDS = 300


def api(path, body=None):
    request = urllib.request.Request(
        f'https://api.github.com/repos/{REPO}/actions/{path}',
        data=None if body is None else json.dumps(body).encode(),
        headers={'Content-Type': 'application/json', 'X-GitHub-Api-Version': '2026-03-10'})
    request.add_unredirected_header('Authorization', 'Bearer ' + os.environ['GH_TOKEN'])
    with urllib.request.urlopen(request, timeout=20) as response:
        return json.loads(response.read() or b'{}')


def first_read(request, path, sleep):
    # Dispatch can acknowledge a run before its attempt index is visible.
    # Only retry the initial GET. Never retry either state-changing request.
    for attempt in range(7):
        try:
            return request(path)
        except urllib.error.HTTPError as error:
            if error.code != 404 or attempt == 6:
                raise
            delay = min(2 ** attempt, 10)
            print(f'Waiting {delay}s for {path} visibility', flush=True)
            sleep(delay)


def verify_source(data, run, env):
    if (data['id'] != run or data['run_attempt'] != 1 or data['event'] != 'workflow_dispatch'
            or data['path'] != '.github/workflows/' + WORKFLOW
            or data['head_repository']['id'] != 1306396623 or data['repository']['id'] != 1306396623
            or data['triggering_actor']['login'] != data['actor']['login']
            or data['head_repository']['full_name'] != REPO or data['head_sha'] != env['GITHUB_SHA']
            or data['head_branch'] != env['GITHUB_REF_NAME']
            or data['actor']['login'] != 'github-actions[bot]'):
        raise RuntimeError('Unexpected dispatched workflow')


def watch(run, role, lane, sha, request=api, now=time.time, sleep=time.sleep):
    path = f'runs/{run}'
    assigned = False
    runner = None
    cancelling = None
    start = now()
    last = None
    url = path + '/attempts/1/jobs?per_page=100'
    first = True
    while True:
        jobs = (first_read(request, url, sleep) if first else request(url))['jobs']
        first = False
        active = [j for j in jobs if j['conclusion'] != 'skipped']
        if not active:
            if now() - start > 120:
                raise RuntimeError('Missing candidate')
            sleep(5)
            continue
        job, = active
        if (job['name'] != f'{lane} {role}' or job['head_sha'] != sha or
                job['run_attempt'] != 1 or job['run_id'] != run):
            raise RuntimeError('Wrong candidate')
        elapsed = now() - datetime.fromisoformat(job['created_at'].replace('Z', '+00:00')).timestamp()
        status = job['status']
        if job['runner_id']:
            if lane != 'hosted':
                actual = job['runner_id'], job['runner_name'], str(job['runner_group_name']).lower()
                if role == 'winrn':
                    valid = actual == WIN
                else:
                    valid = (actual[0] in MACS and MACS[actual[0]] == actual[1]
                             and job.get('runner_group_id') == 1 and actual[2] == 'default'
                             and {'self-hosted', 'macOS', 'ARM64'} <= set(job.get('labels') or []))
                if not valid or (runner is not None and runner != actual):
                    raise RuntimeError('Wrong runner')
                runner = actual
            assigned = True
        elif status == 'in_progress' or job.get('steps') or job.get('runner_name'):
            # A partial assignment record is never permission to switch machines.
            assigned = True
        state = status, assigned, tuple(s['name'] for s in job.get('steps', []) if s['status'] == 'in_progress')
        if last != state or now() - logged >= 120:
            last, logged = state, now()
            print(job['html_url'], job['runner_name'], job['runner_id'], state, int(elapsed), flush=True)
        if status == 'completed':
            if cancelling is not None and not assigned and job['conclusion'] == 'cancelled':
                return False
            if assigned and job['runner_id'] and job['conclusion'] == 'success':
                return True
            raise RuntimeError('Candidate failed: ' + str(job['conclusion']))
        if cancelling is not None:
            if now() - cancelling >= 90:
                raise RuntimeError('Unconfirmed cancellation')
        elif lane != 'hosted' and not assigned and status == 'queued' and elapsed >= QUEUE_SECONDS:
            cancelling = now()
            request(path + '/cancel', {})
        sleep(15 if assigned else 5)


def route(env):
    role, sha = env['ROLE'], env['GITHUB_SHA']
    if env['GITHUB_REPOSITORY'] != REPO or env['GITHUB_RUN_ATTEMPT'] != '1':
        raise ValueError('Unexpected controller')
    for lane in ('blocked' if role == 'queue-test' else 'local', 'hosted'):
        inputs = dict(tag=sha, role=role, lane=lane, parent=env['GITHUB_RUN_ID'],
                      build=env['BUILD'], cadence=env['CADENCE'], preview=env['PREVIEW'])
        response = api(f'workflows/{WORKFLOW}/dispatches',
                       {'ref': env['GITHUB_REF_NAME'], 'inputs': inputs})
        run = int(response['workflow_run_id'])
        print(f'{role} {lane} https://github.com/{REPO}/actions/runs/{run}', flush=True)
        verify_source(first_read(api, f'runs/{run}', time.sleep), run, env)
        if watch(run, role, lane, sha):
            return
    raise RuntimeError('No successful candidate')


if __name__ == '__main__':
    route(os.environ)
