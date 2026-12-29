"""One isolated, read-only validation run per queue attempt. Never rerun a build."""
from datetime import datetime
import json
import os
import re
import time
import urllib.error
import urllib.request

REPO = 'Mostorm-Labs/axiom'
WORKFLOW = 'rn-sdk-release.yml'
MACS = {490: 'mac-ci-arm64-02', 666: 'mac-ci-arm64-03-Gin'}
QUEUE_SECONDS = 300
RN_ROLES = {'apple', 'local-test', 'queue-test'}
SDK_ROLES = {'owner', 'web', 'protocol', 'g0', 'g1'}


def api(path, body=None, *, actions=True):
    request = urllib.request.Request(
        f'https://api.github.com/repos/{REPO}/' + ('actions/' if actions else '') + path,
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


# Jobs can briefly list unresolved, unassigned matrix names before "skipped".
# Never treat these rows as evidence or ignore a second assigned job.
PLACEHOLDERS = {
    'rn / standalone', 'rn / ${{ inputs.lane }} owner', 'rn / ${{ inputs.lane }} ${{ inputs.role }}',
    "rn / inputs.role && format('{0} {1}', inputs.lane, inputs.role) || format('native ({0})', matrix.platform)",
}


def assigned_runner(job, lane, role, target):
    if role == 'winrn':
        raise RuntimeError('Unsupported role')
    actual = job['runner_id'], job['runner_name'], str(job.get('runner_group_name')).lower()
    if lane == 'hosted':
        label = 'macos-15'
        valid = actual[2] == 'github actions' and job.get('labels') == [label]
    else:
        valid = (actual[0] in MACS and MACS[actual[0]] == actual[1]
                 and job.get('runner_group_id') == 1 and actual[2] == 'default'
                 and {'self-hosted', 'macOS', 'ARM64'} <= set(job.get('labels') or []))
        if target in ('02', '03'):
            label = {'02': 'axiom-delivery-490', '03': 'mac-ci-arm64-03'}[target]
            valid = valid and actual[0] == {'02': 490, '03': 666}[target] and label in job['labels']
    if not valid:
        raise RuntimeError('Wrong runner')
    return actual


def watch(run, role, lane, sha, request=api, now=time.time, sleep=time.sleep, target="pool", *, ref=None):
    path = f'runs/{run}'
    assigned = False
    runner = None
    cancelling = None
    incomplete_since = None
    guard_id = None
    last = None
    candidate = None
    url = path + '/attempts/1/jobs?per_page=100'
    first = True
    while True:
        page = first_read(request, url, sleep) if first else request(url)
        first = False
        if incomplete_since is not None and now() - incomplete_since >= 120:
            raise RuntimeError('Incomplete child proof')
        if cancelling is not None and now() - cancelling >= 90:
            raise RuntimeError('Unconfirmed cancellation')
        jobs = page['jobs']
        count = page['total_count']
        if not len(jobs) <= count <= 100 or len({j['id'] for j in jobs}) != len(jobs):
            raise RuntimeError('Ambiguous child page')
        guards, active, pending = [], [], set()
        for j in jobs:
            if j['head_sha'] != sha or j['run_id'] != run or j['run_attempt'] != 1:
                raise RuntimeError('Wrong child binding')
            name = j['name']
            if name == 'rn / source / verify':
                if (guards or guard_id not in (None, j['id']) or j['conclusion'] not in (None, 'success')
                        or (j['status'] == 'completed') != (j['conclusion'] == 'success')):
                    raise RuntimeError('Rejected release source')
                guard_id = j['id']
                guards.append(j)
            elif name == f'rn / {lane} {role}':
                current = j['id'], j['created_at']
                if active or candidate not in (None, current):
                    raise RuntimeError('Ambiguous or changed candidate')
                candidate = current
                if j['runner_id']:
                    actual = assigned_runner(j, lane, role, target)
                    if runner is not None and runner != actual:
                        raise RuntimeError('Wrong runner')
                    runner = actual
                    assigned = True
                elif (j['status'] == 'in_progress' or j.get('steps') or j.get('runner_name')
                      or j.get('runner_group_id') or j.get('runner_group_name')):
                    assigned = True
                active.append(j)
            elif j['conclusion'] != 'skipped':
                if (name not in PLACEHOLDERS or name in pending or j['runner_id'] or j.get('steps')
                        or j.get('runner_name') or j['conclusion'] or j['status'] not in ('queued', 'waiting', 'pending')):
                    raise RuntimeError('Unexpected active child')
                pending.add(name)
        # Assignment remains latched even across partial observations. An incomplete
        # page never authorizes cancellation, fallback or a successful result.
        if (not guards or guards[0]['conclusion'] != 'success' or not active or pending or count != len(jobs)):
            if incomplete_since is None:
                incomplete_since = now()
            if not ref or (active and active[0]['status'] == 'completed'):
                raise RuntimeError('Incomplete child proof')
            snapshot = request(path)
            verify_source(snapshot, run, {'GITHUB_SHA': sha, 'GITHUB_REF_NAME': ref})
            if snapshot['status'] not in ('queued', 'in_progress', 'pending', 'waiting', 'requested'):
                raise RuntimeError('Child ended without complete proof')
            sleep(5)
            continue
        incomplete_since = None
        job, = active
        elapsed = now() - datetime.fromisoformat(job['created_at'].replace('Z', '+00:00')).timestamp()
        status = job['status']
        state = status, assigned, tuple(s['name'] for s in job.get('steps', []) if s['status'] == 'in_progress')
        if last != state or now() - logged >= 120:
            last, logged = state, now()
            print(job['html_url'], job['runner_name'], job['runner_id'], state, int(elapsed), flush=True)
        if status == 'completed':
            if (cancelling is not None and not assigned and job['conclusion'] == 'cancelled'
                    and job['runner_id'] == 0 and job.get('steps') == []
                    and not job.get('runner_group_id') and not job.get('runner_group_name')):
                return False
            if assigned and job['runner_id'] and job['conclusion'] == 'success':
                return ('hosted' if lane == 'hosted' else str(job['runner_id'])) if role == 'owner' else True
            raise RuntimeError('Candidate failed: ' + str(job['conclusion']))
        if (cancelling is None and lane != 'hosted' and not assigned
                and status == 'queued' and elapsed >= QUEUE_SECONDS):
            cancelling = now()
            request(path + '/cancel', {})
        sleep(15 if assigned else 5)


def verify_controller(env, role, target, *, request=None):
    request = request or api
    sha = env['GITHUB_SHA']
    ref = env.get('GITHUB_REF', '')
    entry = WORKFLOW if role in RN_ROLES else 'sdk-preview-release.yml'
    if (env.get('GITHUB_REPOSITORY') != REPO or env.get('GITHUB_RUN_ATTEMPT') != '1'
            or env.get('GITHUB_EVENT_NAME') != 'workflow_dispatch'
            or env.get('CONTROL_REF') != f'{REPO}/.github/workflows/sdk-route.yml@refs/heads/main'
            or env.get('GITHUB_WORKFLOW_REF') != f'{REPO}/.github/workflows/{entry}@{ref}'
            or env.get('GITHUB_WORKFLOW_SHA') != sha
            or not re.fullmatch('[0-9a-f]{40}', sha)
            or not (ref.startswith('refs/heads/') or re.fullmatch(r'refs/tags/v[0-9]+\.[0-9]+\.[0-9]+', ref))):
        raise ValueError('Untrusted controller context')
    if request(f'commits/{ref}', actions=False)['sha'] != sha:
        raise ValueError('Controller revision drifted')
    if target != 'hosted':
        tag = bool(re.fullmatch(r'refs/tags/v[0-9]+\.[0-9]+\.[0-9]+', ref))
        if ref != 'refs/heads/main':
            if role in RN_ROLES or not tag or env.get('GITHUB_REF_PROTECTED') != 'true':
                raise ValueError('Local Mac validation requires exact main or protected release tag')
        main = request('commits/refs/heads/main', actions=False)['sha']
        if main != sha or env.get('CONTROL_SHA') != main or env.get('GITHUB_WORKFLOW_SHA') != main:
            raise ValueError('Local Mac dispatch requires exact current main')


def route(env, *, request=None):
    request = request or api
    role, sha = env['ROLE'], env['GITHUB_SHA']
    if role not in RN_ROLES | SDK_ROLES:
        raise ValueError('Unexpected validation role')
    if env['GITHUB_REPOSITORY'] != REPO or env['GITHUB_RUN_ATTEMPT'] != '1':
        raise ValueError('Unexpected controller')
    from mac_policy import choose, selector
    mode = env.get('POLICY') or 'hosted'
    target = 'pool' if role in ('queue-test', 'owner') else choose(mode, {'02','03','hosted'}, int(env['GITHUB_RUN_ID']))
    if role == 'owner':
        if mode not in {'pool', '02', '03', 'hosted'}:
            raise ValueError('Invalid owner policy')
        target = mode
    verify_controller(env, role, target, request=request)
    lanes = ('blocked' if role == 'queue-test' else 'local', 'hosted')
    if target == 'hosted':
        lanes = ('hosted',)
    elif env.get('FORMAL') == 'true':
        lanes = ('local',)
    for lane in lanes:
        inputs = dict(target=target, tag=sha, role=role, lane=lane, parent=env['GITHUB_RUN_ID'],
                      build=env['BUILD'], cadence=env['CADENCE'], preview=env['PREVIEW'])
        response = request(f'workflows/{WORKFLOW}/dispatches',
                           {'ref': env['GITHUB_REF_NAME'], 'inputs': inputs})
        run = int(response['workflow_run_id'])
        print(f'{role} {lane} https://github.com/{REPO}/actions/runs/{run}', flush=True)
        verify_source(first_read(request, f'runs/{run}', time.sleep), run, env)
        result = watch(run, role, lane, sha, request=request, target=target, ref=env['GITHUB_REF_NAME'])
        if not result and lane != lanes[-1]:
            terminal = request(f'runs/{run}')
            verify_source(terminal, run, env)
            if terminal['status'] != 'completed' or terminal['conclusion'] != 'cancelled':
                raise RuntimeError('Unconfirmed child cancellation')
        if result:
            if role == 'owner':
                policy = {'490': '02', '666': '03', 'hosted': 'hosted'}[result]
                with open(env['GITHUB_OUTPUT'], 'a') as output:
                    print('owner=' + result, file=output)
                    print('policy=' + policy, file=output)
                    print('selector=' + json.dumps(selector(policy), separators=(',', ':')), file=output)
            return
    raise RuntimeError('No successful candidate')


if __name__ == '__main__':
    route(os.environ)
