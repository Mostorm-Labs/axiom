"""One isolated, read-only validation run per queue attempt. Never rerun a build."""
from datetime import datetime
import json
import os
import re
import time
import urllib.error
import urllib.request
import urllib.parse

REPO = 'Mostorm-Labs/axiom'
WORKFLOW = 'pr-apple-local.yml'
PR_LABELS = {'self-hosted', 'macOS', 'ARM64'}
ROLES = ('bundle', 'ios-arm64', 'ios-simulator-arm64', 'adapter', 'macos-arm64', 'mac_host')
QUEUE_SECONDS = 300


def api(path, body=None, *, actions=True):
    # The 2026 PR detail response omits merge_commit_sha. Dispatch still
    # requires the newer response contract with workflow_run_id.
    detail = not actions and body is None and re.fullmatch(r'pulls/[1-9][0-9]*', path)
    version = '2022-11-28' if detail else '2026-03-10'
    request = urllib.request.Request(
        f'https://api.github.com/repos/{REPO}/' + ('actions/' if actions else '') + path,
        data=None if body is None else json.dumps(body).encode(),
        headers={'Content-Type': 'application/json', 'X-GitHub-Api-Version': version})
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
            or data['repository'].get('id') != 1306396623 or data['head_repository'].get('id') != 1306396623
            or data['triggering_actor']['login'] != 'github-actions[bot]'
            or data['head_repository']['full_name'] != REPO or data['head_sha'] != env['GITHUB_SHA']
            or data['head_branch'] != env['GITHUB_REF_NAME']
            or data['actor']['login'] != 'github-actions[bot]'):
        raise RuntimeError('Unexpected dispatched workflow')


def expected_mac(job):
    hosts = {'02': (490, 'mac-ci-arm64-02', 'axiom-delivery-490'),
             '03': (666, 'mac-ci-arm64-03-Gin', 'mac-ci-arm64-03')}
    policy = os.environ.get('PR_POLICY', 'local-first')
    for key, (identity, name, label) in hosts.items():
        if policy not in ('local-first', 'auto', key):
            continue
        labels = PR_LABELS | ({label} if policy == key else set())
        if (job['runner_id'] == identity and job['runner_name'] == name
                and job.get('runner_group_id') == 1 and job.get('runner_group_name') == 'default'
                and set(job.get('labels') or []) == labels):
            return True
    return False


def watch(run, role, lane, sha, request=api, now=time.time, sleep=time.sleep):
    path = f'runs/{run}'
    assigned = False
    runner_id = None
    first_identity = None
    cancelling = None
    start = now()
    last = None
    url = path + '/attempts/1/jobs?per_page=100'
    first = True
    while True:
        page = first_read(request, url, sleep) if first else request(url)
        jobs = page['jobs']
        if page['total_count'] != len(jobs):
            raise RuntimeError('Incomplete worker page')
        first = False
        if len(jobs) > 1 or (jobs and jobs[0]['conclusion'] == 'skipped'):
            raise RuntimeError('Ambiguous or skipped worker')
        active = jobs
        if not active:
            if now() - start > 120:
                raise RuntimeError('Missing candidate')
            sleep(5)
            continue
        job, = active
        if (job['name'] != f'{lane} {role}' or job['head_sha'] != sha or
                job['run_attempt'] != 1 or job['run_id'] != run):
            raise RuntimeError('Wrong candidate')
        identity = job['id'], job['created_at']
        if first_identity is None:
            first_identity = identity
        if identity != first_identity or job['status'] not in ('queued', 'in_progress', 'completed'):
            raise RuntimeError('Ambiguous candidate')
        elapsed = now() - datetime.fromisoformat(job['created_at'].replace('Z', '+00:00')).timestamp()
        status = job['status']
        if job['runner_id']:
            if not expected_mac(job) or runner_id not in (None, job['runner_id']):
                raise RuntimeError('Wrong runner')
            runner_id = job['runner_id']
            assigned = True
        elif (status == 'in_progress' or job['steps'] or job['runner_name']
              or job['runner_group_id'] or job['runner_group_name']):
            # A partial assignment record is never permission to switch machines.
            assigned = True
        state = status, assigned, tuple(s['name'] for s in job.get('steps', []) if s['status'] == 'in_progress')
        if last != state or now() - logged >= 120:
            last, logged = state, now()
            print(job['html_url'], job['runner_name'], job['runner_id'], state, int(elapsed), flush=True)
        if status == 'completed':
            if (cancelling is not None and not assigned and job['conclusion'] == 'cancelled'
                    and job['runner_id'] == 0 and job['steps'] == []):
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


def validate(source, pr, parents, base, review):
    head = source['head_sha']
    if (source['path'] != '.github/workflows/pr-gate.yml' or source['event'] != 'pull_request'
            or source['status'] != 'in_progress' or source['run_attempt'] != 1
            or any(repo.get('id') != 1306396623 for repo in (
                source['head_repository'], pr['head']['repo'], pr['base']['repo']))
            or any(actor.get('id') != 136231429 for actor in (
                source['actor'], source['triggering_actor'], pr['user']))
            or source['head_repository']['full_name'] != REPO
            or pr['head']['repo']['full_name'] != REPO or pr['base']['repo']['full_name'] != REPO
            or pr['base']['ref'] != 'main' or pr['state'] != 'open'
            or source['actor']['login'] != 'luckievan' or source['triggering_actor']['login'] != 'luckievan'
            or pr['user']['login'] != 'luckievan' or pr['head']['sha'] != head
            or pr['base']['sha'] != base or review != base + ':' + head
            or [p['sha'] for p in parents] != [base, head]):
        raise ValueError('Unreviewed or superseded PR')


def snapshot(parent, source=None):
    branch = api('branches/main', actions=False)
    if (branch['commit']['sha'] != os.environ['GITHUB_SHA'] or
            not os.environ['REVIEW'].startswith(os.environ['GITHUB_SHA'] + ':')):
        raise ValueError('Unapproved or changed main')
    if source is None:
        source = api(f'runs/{parent}')
    link, = source['pull_requests']
    number = int(link['number'])
    pr = api(f'pulls/{number}', actions=False)
    merge = api(f'commits/refs/pull/{number}/merge', actions=False)
    policy = os.environ['PR_POLICY']
    if (policy not in ('02', '03', 'auto', 'local-first')
            or (policy == 'auto' and merge['sha'][0] in '0123')):
        raise ValueError('Local policy disallows this merge')
    validate(source, pr, merge['parents'], os.environ['GITHUB_SHA'], os.environ['REVIEW'])
    if (link['id'] != pr['id'] or link['base']['sha'] != pr['base']['sha']
            or link['head']['sha'] != pr['head']['sha'] or source['workflow_id'] != 464187055
            or source['display_title'] != f"verify #{number} main {pr['base']['sha']} {merge['sha']} {pr['changed_files']} review"):
        raise ValueError('Wrong request identity')
    if not pr.get('merge_commit_sha'):
        raise ValueError('Missing PR merge SHA')
    if (source['id'] != parent or merge['sha'] != pr['merge_commit_sha']
            or source['head_branch'] != pr['head']['ref']
            or api('git/ref/heads/' + urllib.parse.quote(pr['head']['ref'], safe='/'),
                   actions=False)['object']['sha'] != pr['head']['sha']):
        raise ValueError('PR merge changed')
    return merge['sha']


def verify_assignment(run, role, sha):
    # Do not rely solely on the asynchronous controller to reject a wrong host.
    page = api(f'runs/{run}/attempts/1/jobs?per_page=100')
    if page['total_count'] != 1:
        raise ValueError('Ambiguous assignment')
    job, = page['jobs']
    if (job['run_id'] != run or job['run_attempt'] != 1 or job['head_sha'] != sha
            or job['name'] != f'local {role}' or job['status'] != 'in_progress'
            or not expected_mac(job)):
        raise ValueError('Unverified worker assignment')


def unique_controller(parent):
    sha = os.environ['GITHUB_SHA']
    data = api(f'workflows/pr-apple-controller.yml/runs?event=workflow_run&head_sha={sha}&per_page=100')
    matches = [r['id'] for r in data['workflow_runs'] if r['display_title'] == f'Apple request {parent}']
    if data['total_count'] != len(data['workflow_runs']) or matches != [int(os.environ['GITHUB_RUN_ID'])]:
        raise ValueError('Missing or duplicate Apple controller')


def dispatch(parent, role, merge):
    if role not in ROLES:
        raise ValueError('Unknown check')
    # The PR must have requested this role for this exact merge. Allow time
    # for its classification and reusable workflow expansion.
    for _ in range(120):
        jobs = api(f'runs/{parent}/attempts/1/jobs?per_page=100')['jobs']
        requests = [j for j in jobs if (j['name'].startswith((f'mac_bundle / Apple request bundle {merge} ', f'headless / Apple request bundle {merge} '))
                    if role == 'bundle' else j['name'].endswith(f' / Apple request {role} {merge}'))]
        if requests:
            break
        time.sleep(15)
    if len(requests) != 1 or requests[0]['status'] not in ('queued', 'in_progress') or snapshot(parent) != merge:
        raise ValueError('Missing, stale or ambiguous PR request')
    if role == 'bundle':
        from pr_bundle import request
        request(parent, merge)
    unique_controller(parent)
    response = api(f'workflows/{WORKFLOW}/dispatches', {
        'ref': 'main', 'inputs': dict(parent=str(parent), role=role, merge=merge,
                                      base=os.environ['GITHUB_SHA'])})
    run = int(response['workflow_run_id'])
    print(f'https://github.com/{REPO}/actions/runs/{run}', flush=True)
    verify_source(first_read(api, f'runs/{run}', time.sleep), run, os.environ)
    local = watch(run, role, 'local', os.environ['GITHUB_SHA'])
    if not local:
        terminal = api(f'runs/{run}')
        verify_source(terminal, run, os.environ)
        if terminal['status'] != 'completed' or terminal['conclusion'] != 'cancelled':
            raise ValueError('Cancellation not confirmed')
    if snapshot(parent) != merge:
        raise ValueError('Stale result')
    if role == 'bundle':
        unique_controller(parent)
        from pr_bundle import child
        for _ in range(18):
            observed = child(parent, merge, os.environ['GITHUB_SHA'])
            if observed['id'] != run:
                raise ValueError('Unrelated dispatch')
            if observed['status'] == 'completed':
                if observed['conclusion'] != ('success' if local else 'cancelled'):
                    raise ValueError('Wrong final worker status')
                break
            time.sleep(5)
        else:
            raise ValueError('Worker completion not confirmed')
        if snapshot(parent) != merge:
            raise ValueError('Parent changed before handoff')
    with open(os.environ['GITHUB_OUTPUT'], 'a') as out:
        print('route=' + ('local' if local else 'hosted'), file=out)
        print('merge=' + merge, file=out)


def classify_request(parent, source=None):
    # The trusted classifier reads metadata only. No checkout of the PR here.
    import sys
    sys.path.insert(0, os.environ['GITHUB_WORKSPACE'])
    from tools.ci.classify import SDK_RELEASE, VERSION_CHECKS, classify, mac_mode, needs_simulator
    if source is None:
        source = api(f'runs/{parent}')
    number = int(source['pull_requests'][0]['number'])
    count = api(f'pulls/{number}', actions=False)['changed_files']
    files = []
    for page in range(1, min(30, (count + 99) // 100) + 1):
        files.extend(api(f'pulls/{number}/files?per_page=100&page={page}', actions=False))
    paths = [f[key] for f in files for key in ('filename', 'previous_filename') if key in f]
    if len(files) != count:
        raise ValueError('Incomplete file list')
    lanes = classify(paths)
    # Mirror classify.py's handoff rotation using only trusted REST metadata.
    # Keep ordinary lanes for mixed edits. A rename contributes two paths.
    rotation = {SDK_RELEASE, '.github/workflows/sdk-execute.yml',
                'tools/release/tests/release-entry.test.cjs'}
    if (count == len(paths) == len(rotation) and set(paths) == rotation
            and all(f.get('status') == 'modified' for f in files)):
        lanes |= VERSION_CHECKS
    if mac_mode(lanes) == 'none':
        return None
    if mac_mode(lanes) != 'single':
        return []
    roles = []
    if 'apple' in lanes:
        roles += ['ios-arm64', 'adapter']
        if needs_simulator(paths):
            roles.append('ios-simulator-arm64')
    if 'macos' in lanes:
        roles.append('macos-arm64')
    if 'mac_host' in lanes:
        roles.append('mac_host')
    return roles


def ready_parent(parent):
    # requested can precede both startup and expansion of REST metadata.
    # Share one bounded GET budget. Never retry an identity conflict or a write.
    deadline = time.monotonic() + 1800
    base = os.environ['GITHUB_SHA']
    for _ in range(180):
        if time.monotonic() >= deadline:
            break
        source = api(f'runs/{parent}')
        trigger = source.get('triggering_actor')
        links = source.get('pull_requests')
        title = source.get('display_title')
        if (source['id'] != parent or source['repository']['id'] != 1306396623
                or source['workflow_id'] != 464187055 or source['event'] != 'pull_request'
                or source['path'] != '.github/workflows/pr-gate.yml'
                or source['run_attempt'] != 1 or source['head_repository']['id'] != 1306396623
                or source['head_repository']['full_name'] != REPO
                or any(user.get('id') != 136231429 or user.get('login') != 'luckievan'
                       for user in ([source['actor'], trigger] if trigger else [source['actor']]))
                or os.environ['REVIEW'] != base + ':' + source['head_sha']):
            raise ValueError('Unreviewed parent run')
        if source['status'] not in ('in_progress', 'queued', 'waiting', 'pending', 'requested'):
            raise ValueError('Inactive parent run')
        if title and (not title.startswith('verify #') or not title.endswith(' review')):
            raise ValueError('Wrong parent title')
        if links:
            link, = links
            if link['head']['sha'] != source['head_sha'] or link['base']['sha'] != base:
                raise ValueError('Wrong parent association')
            if title and not title.startswith(f"verify #{link['number']} main {base} "):
                raise ValueError('Wrong parent title')
        if source['status'] == 'in_progress' and trigger and links and title:
            if time.monotonic() < deadline:
                return source
            break
        time.sleep(min(10, max(0, deadline - time.monotonic())))
    raise RuntimeError('Parent metadata did not become ready')


def decision(jobs, roles, merge):
    # Hosted depends on the proxy. Its queued placeholder can precede even
    # the creation of the proxy, so it cannot establish the route.
    prefixes = ('mac_bundle / Apple request bundle ', 'headless / Apple request bundle ')
    bundle = [j for j in jobs if j['name'].startswith(prefixes) and j.get('conclusion') != 'skipped']
    if bundle:
        job, = bundle
        if not job['name'].startswith(tuple(p + merge + ' ' for p in prefixes)):
            raise ValueError('Wrong bundle merge')
        if job['status'] == 'in_progress':
            return ['bundle']
        if job['status'] not in ('queued', 'waiting', 'pending', 'requested'):
            raise ValueError('Inactive bundle')
        return None
    for role in roles:
        matches = [j for j in jobs if j['name'].endswith(f' / Apple request {role} {merge}')]
        if matches:
            job, = matches
            if job['status'] in ('queued', 'in_progress'):
                return roles
    if any(j['name'] in ('headless / Hosted Mac verification', 'mac_bundle / Hosted Mac verification')
           and (j['status'] == 'in_progress' or j.get('conclusion') == 'success') for j in jobs):
        return []
    return None


def prepare(parent):
    deadline = time.monotonic() + 1800
    source = ready_parent(parent)
    merge = snapshot(parent, source)
    roles = classify_request(parent, source)
    if roles is None:
        roles = []  # Trusted classifier selected no Mac lanes.
    else:
        for _ in range(120):
            if time.monotonic() >= deadline:
                break
            page = api(f'runs/{parent}/attempts/1/jobs?per_page=100')
            if page['total_count'] != len(page['jobs']):
                raise ValueError('Incomplete routing inventory')
            result = decision(page['jobs'], roles, merge)
            if result is not None:
                roles = result
                break
            current = api(f'runs/{parent}')
            if (current['run_attempt'] != 1 or current['status'] not in
                    ('in_progress', 'queued', 'waiting', 'pending', 'requested')):
                raise ValueError('Inactive parent during routing')
            time.sleep(min(5, max(0, deadline - time.monotonic())))
        else:
            raise RuntimeError('Missing routing decision')
    if time.monotonic() >= deadline:
        raise RuntimeError('Routing deadline exceeded')
    with open(os.environ['GITHUB_OUTPUT'], 'a') as out:
        print('roles=' + json.dumps(roles), file=out)
        print('merge=' + merge, file=out)


if __name__ == '__main__':
    parent = int(os.environ['PARENT'])
    if os.environ['GITHUB_RUN_ATTEMPT'] != '1':
        raise ValueError('Use a fresh request')
    if os.environ['MODE'] == 'prepare':
        prepare(parent)
    elif os.environ['MODE'] == 'dispatch':
        dispatch(parent, os.environ['ROLE'], os.environ['MERGE'])
    elif os.environ['MODE'] != 'verify' or snapshot(parent) != os.environ['MERGE']:
        raise ValueError('Stale local assignment')
    else:
        run = int(os.environ['GITHUB_RUN_ID'])
        verify_source(api(f'runs/{run}'), run, os.environ)
        verify_assignment(run, os.environ['ROLE'], os.environ['GITHUB_SHA'])
        commit = api('git/commits/' + os.environ['MERGE'], actions=False)
        tree = commit['tree']['sha']
        if commit['sha'] != os.environ['MERGE'] or len(tree) != 40 or set(tree) - set('0123456789abcdef'):
            raise ValueError('Unexpected reviewed tree')
        with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
            print('tree=' + tree, file=output)
