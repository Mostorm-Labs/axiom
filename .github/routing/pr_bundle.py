"""Read-only parent/worker checks for a reviewed, single-queue Apple bundle."""
import hashlib
import io
import json
import os
import re
import sys
import urllib.request
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pr_apple as route

KEYS = {'macos-arm64':'native', 'ios-arm64':'device', 'ios-simulator-arm64':'simulator',
        'adapter':'adapter', 'mac_host':'darwin'}


CHECKS = set("""apple-build apple-runtime apple-host metal ink-work render-cpu render-geometry
render-frame render-cache render-text render-headless render-gpu render-brush render-background
render-bounds render-batch render-objects""".split())


def roles(value):
    items = value.split(',')
    if not items or len(set(items)) != len(items) or not set(items).intersection(KEYS) or set(items) - KEYS.keys() - CHECKS:
        raise ValueError('Invalid role list')
    return sorted(items)


def request(parent, merge):
    page = route.api(f'runs/{parent}/attempts/1/jobs?per_page=100')
    if page['total_count'] != len(page['jobs']):
        raise ValueError('Incomplete request inventory')
    prefix = f'mac_bundle / Apple request bundle {merge} '
    job, = [j for j in page['jobs'] if j['name'].startswith(prefix)]
    if (job['run_id'] != parent or job['run_attempt'] != 1 or job['status'] != 'in_progress'
            or job['head_sha'] != os.environ['REVIEW'].split(':')[1]):
        raise ValueError('Stale parent proxy')
    return job['id'], roles(job['name'][len(prefix):])


def child(parent, merge, base):
    title = f'Apple worker {parent} bundle {merge}'
    page = route.api(f'workflows/{route.WORKFLOW}/runs?event=workflow_dispatch&head_sha={base}&per_page=100')
    matches = [r for r in page['workflow_runs'] if r['display_title'] == title]
    if page['total_count'] != len(page['workflow_runs']):
        raise ValueError('Incomplete child inventory')
    run, = matches
    route.verify_source(run, run['id'], dict(GITHUB_SHA=base, GITHUB_REF_NAME='main'))
    return run


def packet(item, raw, expected):
    if (item['expired'] or item['id'] <= 0 or item['workflow_run']['id'] != expected['child']
            or item['workflow_run']['head_sha'] != expected['base']
            or len(raw) != item['size_in_bytes'] or len(raw) > 8_000_000
            or item['digest'] != 'sha256:' + hashlib.sha256(raw).hexdigest()):
        raise ValueError('Wrong evidence archive')
    with zipfile.ZipFile(io.BytesIO(raw)) as archive:
        entry, = archive.infolist()
        if entry.filename != 'bundle.json' or entry.file_size > 8_000_000:
            raise ValueError('Wrong evidence entry')
        body = archive.read(entry)
    digest = hashlib.sha256(body).hexdigest()
    data = json.loads(body)
    if item['name'] != f"apple-proof-{expected['child']}-{digest}" or data.pop('identity') != expected:
        raise ValueError('Wrong evidence identity')
    if set(data) != set(expected['roles']) or not all(data.values()):
        raise ValueError('Missing role evidence')
    for role, record in data.items():
        if role in CHECKS:
            if record != dict(run=str(expected['child']), parent=expected['parent'], merge=expected['merge'],
                              attempt=1, tree=expected['tree'], executor='mac',
                              passed=sorted(CHECKS.intersection(expected['roles']))):
                raise ValueError('Unrelated native checks')
        elif role == 'mac_host':
            if record != 'passed':
                raise ValueError('Missing Darwin checks')
        elif role == 'adapter':
            if (record['format'] != 'axiom-platform-apple-evidence-manifest-v1'
                    or record['sourceCommit'] != expected['merge'] or record['targets'] != ['ios', 'ipados']
                    or not record['files']):
                raise ValueError('Wrong adapter manifest')
        else:
            fixed = dict(format='axiom-ci-native-verification-v1', target=role,
                         source_revision=expected['merge'], tree=expected['tree'], run_id=str(expected['child']),
                         qualification='NOT_QUALIFIED', run_attempt='1')
            if (any(record[k] != v for k,v in fixed.items()) or not record['files']
                    or any(not re.fullmatch('[0-9a-f]{64}', v) for v in record['files'].values())
                    or record['apple']['arch'] != 'arm64' or record['apple']['configuration'] != 'Release'):
                raise ValueError('Wrong native evidence')
    proof = dict(expected, artifact=item['id'], outer=item['digest'], inner=digest)
    for role in CHECKS.intersection(data):
        proof['target_proof'] = data[role]
    return proof


def collect(parent, merge, base, result):
    proxy, selected = request(parent, merge)
    run = child(parent, merge, base)
    rid = run['id']
    job, = route.api(f'runs/{rid}/attempts/1/jobs?per_page=100')['jobs']
    if (job['run_id'] != rid or job['run_attempt'] != 1 or job['name'] != 'local bundle'
            or job['head_sha'] != base or job['status'] != 'completed'
            or run['status'] != 'completed' or run['conclusion'] != job['conclusion']):
        raise ValueError('Invalid completion')
    if result == 'hosted':
        if job['conclusion'] != 'cancelled' or job['runner_id'] != 0 or any(job.get(k) for k in (
                'steps','runner_name','runner_group_id','runner_group_name')) or job['steps'] != []:
            raise ValueError('Worker may have started')
        return None
    if result != 'local' or job['conclusion'] != 'success' or not route.expected_mac(job):
        raise ValueError('Invalid worker')
    commit = route.api('git/commits/' + merge, actions=False)
    head = os.environ['REVIEW'].split(':')[1]
    if commit['sha'] != merge or [p['sha'] for p in commit['parents']] != [base, head]:
        raise ValueError('Wrong merge')
    expected = dict(parent=parent, proxy=proxy, child=rid, job=job['id'], runner=job['runner_id'],
                    base=base, head=head, merge=merge, tree=commit['tree']['sha'], roles=selected, attempt=1)
    path = f'runs/{rid}/artifacts?per_page=100'
    page = route.api(path)
    item, = page['artifacts']
    if page['total_count'] != 1:
        raise ValueError('Ambiguous artifact')
    req = urllib.request.Request(f"https://api.github.com/repos/{route.REPO}/actions/artifacts/{item['id']}/zip")
    req.add_unredirected_header('Authorization', 'Bearer ' + os.environ['GH_TOKEN'])
    with urllib.request.urlopen(req, timeout=45) as response:
        proof = packet(item, response.read(8_000_001), expected)
    if route.api(path)['artifacts'] != [item] or child(parent, merge, base)['id'] != rid:
        raise ValueError('Replaced worker or evidence')
    return proof


def main(env):
    parent, merge, base = int(env['PARENT']), env['MERGE'], env['BASE']
    if env['GITHUB_RUN_ATTEMPT'] != '1' or env['REVIEW'] != base + ':' + env['HEAD']:
        raise ValueError('Stale pair')
    if env['MODE'] == 'worker':
        proxy, selected = request(parent, merge)
        rid = int(env['GITHUB_RUN_ID'])
        if child(parent, merge, base)['id'] != rid or route.snapshot(parent) != merge:
            raise ValueError('Controller mismatch')
        job, = route.api(f'runs/{rid}/attempts/1/jobs?per_page=100')['jobs']
        route.verify_assignment(rid, 'bundle', base)
        commit = route.api('git/commits/' + merge, actions=False)
        identity = dict(parent=parent, proxy=proxy, child=rid, job=job['id'], runner=job['runner_id'],
                        base=base, head=env['HEAD'], merge=merge, tree=commit['tree']['sha'], roles=selected, attempt=1)
        with open(env['GITHUB_OUTPUT'], 'a') as out:
            print('identity=' + json.dumps(identity), file=out)
        return
    if env['MODE'] != 'proxy' or parent != int(env['GITHUB_RUN_ID']) or merge != env['GITHUB_SHA']:
        raise ValueError('Wrong parent')
    proof = collect(parent, merge, base, env['RESULT'])
    current = route.api(f'runs/{parent}')
    if (current['status'] != 'in_progress' or current['run_attempt'] != 1 or current['head_sha'] != env['HEAD']
            or current['event'] != 'pull_request' or current['path'] != '.github/workflows/pr-gate.yml'
            or current['head_repository']['full_name'] != route.REPO):
        raise ValueError('Superseded parent')
    for ref, sha in [('heads/main',base),(env['GITHUB_REF'][5:],merge)]:
        if route.api('git/ref/'+ref, actions=False)['object']['sha'] != sha:
            raise ValueError('Changed ref')
    with open(env['GITHUB_OUTPUT'], 'a') as out:
        print('route='+env['RESULT'], file=out)
        if proof:
            if 'target_proof' in proof:
                print('target_proof='+json.dumps(proof['target_proof']), file=out)
            print('evidence='+json.dumps(proof), file=out)
            for role, key in KEYS.items():
                print(key+'='+('success' if role in proof['roles'] else 'skipped'), file=out)


if __name__ == '__main__':
    main(os.environ)
