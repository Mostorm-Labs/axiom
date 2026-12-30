"""Read-only parent/worker checks for a reviewed, single-queue Apple bundle."""
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pr_apple as route

KEYS = {'macos-arm64':'native', 'ios-arm64':'device', 'ios-simulator-arm64':'simulator',
        'adapter':'adapter', 'mac_host':'darwin'}


CHECKS = set("""apple-build apple-runtime apple-host metal ink-work render-cpu render-geometry
render-frame render-cache render-text render-headless render-gpu render-brush render-background
render-bounds render-batch render-objects""".split())


sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/ci'))
import mac_consumers

def roles(value):
    items = value.split(',')
    if not items or len(set(items)) != len(items) or not set(items).intersection(KEYS) or set(items) - KEYS.keys() - CHECKS - mac_consumers.ALL:
        raise ValueError('Invalid role list')
    return sorted(items)


def request(parent, merge):
    page = route.api(f'runs/{parent}/attempts/1/jobs?per_page=100')
    if page['total_count'] != len(page['jobs']):
        raise ValueError('Incomplete request inventory')
    prefixes = tuple(f'{key} / Apple request bundle {merge} ' for key in ('mac_bundle','headless'))
    job, = [j for j in page['jobs'] if j['name'].startswith(prefixes)]
    prefix, = [p for p in prefixes if job['name'].startswith(p)]
    selected = roles(job['name'][len(prefix):])
    if prefix.startswith('headless'):
        if 'macos-arm64' not in selected or not mac_consumers.validate(selected, ['headless']):
            raise ValueError('Incomplete Headless bundle')
    elif mac_consumers.ALL.intersection(selected):
        raise ValueError('Unexpected installed suite')
    if (job['run_id'] != parent or job['run_attempt'] != 1 or job['status'] != 'in_progress'
            or job['head_sha'] != os.environ['REVIEW'].split(':')[1]):
        raise ValueError('Stale parent proxy')
    return job['id'], selected


def child(parent, merge, base):
    title = f'Apple worker {parent} bundle {merge}'
    page = route.api(f'workflows/{route.WORKFLOW}/runs?event=workflow_dispatch&head_sha={base}&per_page=100')
    matches = [r for r in page['workflow_runs'] if r['display_title'] == title]
    if page['total_count'] != len(page['workflow_runs']):
        raise ValueError('Incomplete child inventory')
    run, = matches
    route.verify_source(run, run['id'], dict(GITHUB_SHA=base, GITHUB_REF_NAME='main'))
    return run


def packet(item, raw, expected, *, extract_browser_out=False):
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
    web = {}
    browser_out_bytes = None
    if mac_consumers.ALL.intersection(expected['roles']):
        handoff = data.pop('handoff')
        if (set(handoff) != {'web', 'web_identity', 'browser_in', 'browser_out_sha256', 'browser_out_json'}
                or not re.fullmatch(
                    f"{expected['parent']}:{expected['merge']}:1:[a-f0-9]{{64}}", handoff['web'])
                or not re.fullmatch(r'[1-9][0-9]*:[a-f0-9]{64}:' + expected['tree'], handoff['web_identity'])
                or not re.fullmatch(r'[1-9][0-9]*:sha256:[a-f0-9]{64}:[a-f0-9]{64}', handoff['browser_in'])
                or not re.fullmatch(r'[a-f0-9]{64}', handoff['browser_out_sha256'])
                or not isinstance(handoff['browser_out_json'], str)):
            raise ValueError('Wrong parent Web receipt')
        browser_out_bytes = handoff['browser_out_json'].encode('utf-8')
        if (not 20 < len(browser_out_bytes) <= 4_000_000
                or hashlib.sha256(browser_out_bytes).hexdigest() != handoff['browser_out_sha256']):
            raise ValueError('Corrupt w5-browser native handoff')
        parsed_out = json.loads(browser_out_bytes)
        if (parsed_out.get('format') != 'axiom-w5-browser-native-v1'
                or parsed_out.get('parent') != expected['parent']
                or parsed_out.get('child') != expected['child']
                or parsed_out.get('merge') != expected['merge']
                or parsed_out.get('tree') != expected['tree']
                or parsed_out.get('webReceipt') != handoff['web']
                or parsed_out.get('inputSha256') != handoff['browser_in'].rsplit(':', 1)[1]):
            raise ValueError('Mismatched w5-browser native handoff')
        web = {k: handoff[k] for k in ('web', 'web_identity', 'browser_in', 'browser_out_sha256')}
    if set(data) != set(expected['roles']) or not all(data.values()):
        raise ValueError('Missing role evidence')
    for role, record in data.items():
        if role in CHECKS | mac_consumers.ALL:
            if record != dict(run=str(expected['child']), parent=expected['parent'], merge=expected['merge'],
                              attempt=1, tree=expected['tree'], executor='mac',
                              passed=sorted((CHECKS | mac_consumers.ALL).intersection(expected['roles']))):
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
    proof = dict(expected, **web, artifact=item['id'], outer=item['digest'], inner=digest)
    for role in (CHECKS | mac_consumers.ALL).intersection(data):
        proof['target_proof'] = data[role]
    return (proof, browser_out_bytes) if extract_browser_out else proof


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
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/ci'))
    from web_handoff import fetch
    page = fetch(path)
    item, = page['artifacts']
    if page['total_count'] != 1 or not 0 < item['size_in_bytes'] <= 8_000_000:
        raise ValueError('Ambiguous or oversized artifact')
    proof = packet(item, fetch(f"artifacts/{item['id']}/zip"), expected)
    if fetch(path)['artifacts'] != [item] or child(parent, merge, base)['id'] != rid:
        raise ValueError('Replaced worker or evidence')
    return proof


def reopen(env, *, get=None, run_node=None, install_fn=None):
    parent, merge, base = int(env['PARENT']), env['MERGE'], env['BASE']
    if (env.get('RUNNER_ENVIRONMENT') != 'github-hosted' or env.get('RUNNER_OS') != 'Linux'
            or env.get('RUNNER_ARCH') != 'X64' or env.get('GITHUB_EVENT_NAME') != 'pull_request'
            or env.get('GITHUB_RUN_ATTEMPT') != '1' or parent != int(env['GITHUB_RUN_ID'])
            or merge != env['GITHUB_SHA']):
        raise ValueError('Unexpected Linux reopen host')
    proof = json.loads(env['EVIDENCE'])
    expected_keys = ('parent', 'proxy', 'child', 'job', 'runner', 'base', 'head', 'merge', 'tree', 'roles', 'attempt')
    expected = {k: proof[k] for k in expected_keys}
    if (expected['parent'] != parent or expected['child'] == parent or expected['base'] != base
            or expected['head'] != env['HEAD'] or expected['merge'] != merge or expected['attempt'] != 1
            or expected['runner'] not in (490, 666)
            or not mac_consumers.validate(expected['roles'], ['headless'])
            or 'macos-arm64' not in expected['roles']
            or not re.fullmatch(f"{parent}:{merge}:1:[a-f0-9]{{64}}", proof.get('web', ''))
            or not re.fullmatch(r'[1-9][0-9]*:[a-f0-9]{64}:' + expected['tree'], proof.get('web_identity', ''))
            or not re.fullmatch(r'[1-9][0-9]*:sha256:[a-f0-9]{64}:[a-f0-9]{64}', proof.get('browser_in', ''))
            or not re.fullmatch(r'[a-f0-9]{64}', proof.get('browser_out_sha256', ''))):
        raise ValueError('Invalid reviewed Headless proof')
    workspace = Path(env['WORKSPACE']).resolve(strict=True)
    actual_sha, actual_tree = subprocess.check_output(
        ['git', '-C', str(workspace), 'rev-parse', 'HEAD', 'HEAD^{tree}'], text=True).split()
    if actual_sha != merge or actual_tree != expected['tree']:
        raise ValueError('Reopen checkout mismatch')
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/ci'))
    from web_handoff import fetch, LIMIT
    get = get or fetch
    current = get(f'runs/{parent}')
    if (current['status'] != 'in_progress' or current['run_attempt'] != 1 or current['head_sha'] != env['HEAD']
            or current['event'] != 'pull_request' or current['path'] != '.github/workflows/pr-gate.yml'
            or current['head_repository']['full_name'] != route.REPO):
        raise ValueError('Superseded parent')
    for ref, sha in [('heads/main', base), (env['GITHUB_REF'][5:], merge)]:
        if get('git/ref/' + ref)['object']['sha'] != sha:
            raise ValueError('Changed ref')
    web_id_str, web_outer, web_tree = proof['web_identity'].split(':')
    web_digest = proof['web'].rsplit(':', 1)[1]
    if web_tree != expected['tree']:
        raise ValueError('Wrong Web tree')
    web_page = get(f'runs/{parent}/artifacts?per_page=100')
    if web_page['total_count'] != len(web_page['artifacts']):
        raise ValueError('Truncated Web artifact inventory')
    web_name = f"ci-sdk-web-mcp-{parent}-1-{merge}-{expected['tree']}-{web_digest}"
    web_item, = [a for a in web_page['artifacts'] if a['name'] == web_name]
    if (web_item['expired'] or web_item['id'] != int(web_id_str)
            or str(web_item['workflow_run']['id']) != str(parent)
            or web_item['workflow_run']['head_sha'] != env['HEAD']
            or web_item['digest'] != 'sha256:' + web_outer
            or not 0 < web_item['size_in_bytes'] <= LIMIT):
        raise ValueError('Invalid parent Web artifact')
    web_raw = get(f"artifacts/{web_item['id']}/zip")
    if len(web_raw) != web_item['size_in_bytes'] or hashlib.sha256(web_raw).hexdigest() != web_outer:
        raise ValueError('Corrupt parent Web archive')
    with zipfile.ZipFile(io.BytesIO(web_raw)) as archive:
        entry, = archive.infolist()
        if entry.filename != 'axiom-sdk-js.zip' or not 0 < entry.file_size <= LIMIT:
            raise ValueError('Unexpected Web archive entry')
        web_zip_bytes = archive.read(entry)
    if hashlib.sha256(web_zip_bytes).hexdigest() != web_digest:
        raise ValueError('Wrong Web SDK digest')
    child_page = get(f"runs/{expected['child']}/artifacts?per_page=100")
    if child_page['total_count'] != 1:
        raise ValueError('Ambiguous child artifact')
    child_item, = child_page['artifacts']
    if (child_item['id'] != proof['artifact'] or child_item['digest'] != proof['outer']
            or child_item['name'] != f"apple-proof-{expected['child']}-{proof['inner']}"):
        raise ValueError('Changed child artifact')
    child_raw = get(f"artifacts/{child_item['id']}/zip")
    checked, browser_out_bytes = packet(child_item, child_raw, expected, extract_browser_out=True)
    if (checked['browser_out_sha256'] != proof['browser_out_sha256']
            or checked['browser_in'] != proof['browser_in']
            or checked['web'] != proof['web']
            or checked['web_identity'] != proof['web_identity']):
        raise ValueError('Mismatched child handoff')
    out_dir = workspace / 'out'
    sdk_dir = out_dir / 'mcp-sdk'
    sdk_dir.mkdir(parents=True, exist_ok=True)
    web_archive = sdk_dir / 'axiom-sdk-js.zip'
    browser_out = out_dir / 'w5-browser-out.json'
    for target in (web_archive, browser_out):
        if target.exists() or target.is_symlink():
            raise FileExistsError(target)
    web_archive.write_bytes(web_zip_bytes)
    browser_out.write_bytes(browser_out_bytes)
    if install_fn is None:
        from tools.ci import test_mcp_sdk
        prior = {k: os.environ.get(k) for k in ('WEB_RECEIPT', 'GITHUB_SHA', 'GITHUB_RUN_ID', 'GITHUB_RUN_ATTEMPT')}
        try:
            os.environ.update(WEB_RECEIPT=proof['web'], GITHUB_SHA=merge,
                              GITHUB_RUN_ID=str(parent), GITHUB_RUN_ATTEMPT='1')
            test_mcp_sdk.install_headless(web_archive, producer=str(parent), root=workspace)
        finally:
            for k, v in prior.items():
                if v is None:
                    os.environ.pop(k, None)
                else:
                    os.environ[k] = v
    else:
        install_fn(web_archive, str(parent), workspace)
    installed_sdk = (workspace / 'packages/axiom-mcp/node_modules/@mostorm/axiom').resolve(strict=True)
    tap = out_dir / 'reopen.tap'
    counts_file = out_dir / 'reopen.counts'
    for target in (tap, counts_file):
        if target.exists() or target.is_symlink():
            raise FileExistsError(target)
    browser_test = 'packages/axiom-mcp/test/headless-browser.test.mjs'
    argv = ['node', '--test', '--test-concurrency=1',
            '--test-reporter=tap', '--test-reporter-destination=' + str(tap),
            '--test-reporter=./tools/ci/mac_report.mjs', '--test-reporter-destination=' + str(counts_file),
            browser_test]
    safe_env = {k: env[k] for k in ('PATH', 'HOME', 'TMPDIR', 'TEMP', 'TMP', 'LANG',
                                    'SSL_CERT_FILE', 'NODE_OPTIONS') if k in env}
    run_env = {**safe_env,
               'AXIOM_W5_WEB_SDK': str(installed_sdk),
               'AXIOM_W5_CHROME': env['AXIOM_W5_CHROME'],
               'AXIOM_W5_BROWSER_STAGE': 'reopen',
               'AXIOM_W5_BROWSER_OUT': str(browser_out.resolve(strict=True)),
               'AXIOM_W5_PR_NATIVE_REVISION': merge,
               'WEB_RECEIPT': proof['web'], 'GITHUB_SHA': merge}
    if run_node is None:
        subprocess.run(argv, cwd=workspace, env=run_env, check=True)
    else:
        run_node(argv, workspace, run_env)
    from tools.ci import mac_schedule
    total = mac_schedule.check_tap(tap.read_text(), 1)
    observed = json.loads(counts_file.read_text())
    if observed != {browser_test: 1} or total != 1:
        raise ValueError('Wrong Linux Chrome reopen test counts')
    return ':'.join((str(parent), str(expected['child']), merge, expected['tree'],
                     web_digest, proof['browser_in'].rsplit(':', 1)[1],
                     proof['browser_out_sha256'], 'linux-chrome'))


def main(env):
    parent, merge, base = int(env['PARENT']), env['MERGE'], env['BASE']
    if env['GITHUB_RUN_ATTEMPT'] != '1' or env['REVIEW'] != base + ':' + env['HEAD']:
        raise ValueError('Stale pair')
    if env['MODE'] == 'reopen':
        browser_proof = reopen(env)
        with open(env['GITHUB_OUTPUT'], 'a') as out:
            print('browser_proof=' + browser_proof, file=out)
        return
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
            if mac_consumers.ALL.intersection(selected):
                from web_handoff import join, fetch
                number = route.api(f'runs/{parent}')['pull_requests'][0]['number']
                name = f"headless / Apple request bundle {merge} " + ','.join(selected)
                receipt, artifact, browser_in = join(fetch, str(parent), 1, env['HEAD'], merge, identity['tree'],
                    Path(f'web{rid}'), runner=env['RUNNER_NAME'], ref=f'refs/pull/{number}/merge',
                    portable=True, w5_browser=True, proxy=(proxy, name))
                if route.snapshot(parent) != merge or request(parent,merge) != (proxy,selected):
                    raise ValueError('Superseded consumer')
                route.verify_assignment(rid,'bundle',base)
                print('web=' + receipt, file=out)
                print('web_identity=' + artifact, file=out)
                print('w5_browser_in=' + browser_in, file=out)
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
            if 'web_identity' in proof:
                print('web_identity='+proof['web_identity'], file=out)
            if 'target_proof' in proof:
                print('target_proof='+json.dumps(proof['target_proof']), file=out)
            print('evidence='+json.dumps(proof), file=out)
            for role, key in KEYS.items():
                print(key+'='+('success' if role in proof['roles'] else 'skipped'), file=out)


if __name__ == '__main__':
    main(os.environ)
