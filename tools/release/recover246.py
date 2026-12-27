"""Release-only continuation for the exact failed push. Never compile or recreate a draft."""
import base64
from datetime import datetime
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from tools.release import (candidate, consumer_package, exchange, local_delivery, protocol_package,
                           protocol_registry, registry_receipt, web_first)
from tools.release.registry_receipt import api, REPO, RID, ENTRY
from tools.release.version_identity import identity

TAG = 'v2.10.12'
REF = 'refs/tags/' + TAG
SHA = '80e2cae11d3a967fcc48691b3d01761962dff553'
TREE = 'a27e45f0338f708e79e497d48a95fff9bfaf19dd'
OBJECT = 'de19e9d38dfdcd92a429322927a54cb876b0e666'
RUN = 52130757805
DRAFT = 499765964
PIN = json.loads(Path(__file__).with_name('build246.json').read_text())
FILES = PIN['files']
ROLE_NAMES = {'windows': 'Build and verify windows', 'apple': 'native-sdk / native (apple)',
              'web': 'Build and verify web', 'metadata': 'verify-release', 'protocol': 'protocol-candidate'}
EXECUTOR = REPO + '/.github/workflows/sdk-execute.yml@main'
JOB = 'sdk / recover-246'


def require(ok):
    if not ok:
        raise ValueError('Build 246 evidence missing or changed')


def sha(text):
    return hashlib.sha256(text.encode()).hexdigest()


def steps(job):
    return {s['name'] for s in job['steps'] if s['conclusion'] == 'success'}


def jobs(run):
    page = api(f'actions/runs/{run}/attempts/1/jobs?per_page=100')
    require(page['total_count'] == len(page['jobs']) and all(
        j['run_id'] == run and j['run_attempt'] == 1 and j['head_sha'] == SHA for j in page['jobs']))
    return page['jobs']


def execution(run, control, event):
    require(run['repository']['id'] == run['head_repository']['id'] == RID == 1306396623
            and run['event'] == event and run['path'] == ENTRY and run['run_attempt'] == 1
            and run['head_branch'] == TAG and run['head_sha'] == SHA
            and all(run[k]['login'] == 'luckievan' and run[k]['id'] == 136231429
                    for k in ('actor', 'triggering_actor'))
            and [w['sha'] for w in run['referenced_workflows'] if w['path'] == EXECUTOR] == [control])


def exact_release():
    item = api(f'releases/{DRAFT}')
    require(item['id'] == DRAFT and item['author']['login'] == 'github-actions[bot]'
            and item['target_commitish'] == SHA and item['tag_name'] == TAG
            and item['name'] == 'Axiom SDK 2.10.12.246' and item['prerelease'] is False
            and type(item['draft']) is bool and sha(item['body'].replace('\r\n', '\n').strip()) == PIN['notes'])
    names = set()
    for asset in item['assets']:
        name = asset['name']
        require(name in FILES and name not in names and asset['state'] == 'uploaded'
                and asset['size'] > 0 and asset['digest'] == 'sha256:' + FILES[name])
        names.add(name)
    require(item['draft'] or names == set(FILES))
    return item, names


def producer(role, job, annotations):
    require(job['name'] == 'sdk / ' + ROLE_NAMES[role] and job['id'] == PIN['packets'][role]['job']
            and job['runner_id'] > 0 and job['conclusion'] == 'success'
            and {'Retain only the sealed release packet', 'Check removal on this hosted producer even on cancellation'} <= steps(job))
    # Apple also runs Windows unit fixtures. Only this producer's own outputs are evidence.
    if role == 'protocol':
        expected = ['Verified protocol SHA256 ' + PIN['protocol'],
                    'Verified protocol packet ' + PIN['packets'][role]['receipt']]
        require(sorted(a for a in annotations if a.startswith('Verified protocol ')) == sorted(expected))
    elif role != 'metadata':
        for name in local_delivery.delivery_roles()[role]:
            prefix = 'Verified ' + name + ' SHA256 '
            require([a for a in annotations if a.startswith(prefix)] == [prefix + FILES[name]])


def original():
    run = api(f'actions/runs/{RUN}')
    execution(run, SHA, 'push')
    require(run['id'] == RUN and run['run_number'] == 246 and run['conclusion'] == 'failure')
    commit = api('git/commits/' + SHA)
    require(commit['tree']['sha'] == TREE and [p['sha'] for p in commit['parents']] == [
        '48c317edd1a113d296064a0fca15efebe13794d4', 'd1918a8305b396d54da6d74a6fde87a93e97e08c'])
    pr = api('pulls/278')
    require(pr['merged'] and pr['merge_commit_sha'] == SHA and pr['merged_by']['id'] == 136231429)
    approval = api('issues/comments/8123455294')
    require(approval['user']['id'] == 136231429 and approval['user']['login'] == 'luckievan'
            and approval['created_at'] == approval['updated_at'] == '2026-12-27T15:10:38Z'
            and approval['created_at'] < pr['merged_at'] < run['created_at']
            and sha(approval['body']) == 'e41a30f3540b7d0bdf9128bde0ea10ee4c37575570743abb53d1c68244d701d2')
    source = jobs(RUN)
    failed, = [j for j in source if j['conclusion'] not in ('success', 'skipped')]
    require(failed['id'] == 161222550861 and failed['name'] == 'sdk / publish'
            and failed['conclusion'] == 'failure' and 'Route formal notification through MosAPI' in steps(failed)
            and [(s['number'], s['name']) for s in failed['steps'] if s['conclusion'] == 'failure']
            == [(15, 'Publish immutable release')])
    for jid in (161196956202, 161206354632, 161206474396, 161221989506, 161222255383, 161222288248):
        job, = [j for j in source if j['id'] == jid]
        require(job['conclusion'] == 'success' and job['runner_id'] > 0)
        if jid == 161196956202:
            require({'Verify signed pre-tag registry receipt and tested merge',
                     'Require approved version PR and latest successful merge validation'} <= steps(job))
    for role, data in PIN['packets'].items():
        job, = [j for j in source if j['id'] == data['job']]
        notes = api(f"check-runs/{job['id']}/annotations?per_page=100")
        require(len(notes) < 100)
        producer(role, job, [a['message'] for a in notes])
    return run


def control_commit(control):
    require(re.fullmatch('[0-9a-f]{40}', control) and api('branches/main')['commit']['sha'] == control)
    commit = api('git/commits/' + control)
    base, head = [p['sha'] for p in commit['parents']]
    require(base == SHA)
    pr, = api('commits/' + control + '/pulls')
    pr = api(f"pulls/{pr['number']}")
    require(pr['merged'] and pr['merge_commit_sha'] == control and pr['base']['ref'] == 'main'
            and pr['head']['sha'] == head and pr['base']['sha'] == base
            and pr['head']['repo']['id'] == pr['base']['repo']['id'] == RID)
    runs = api('actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=' + head + '&per_page=100')
    require(runs['total_count'] == len(runs['workflow_runs']))
    latest = max(runs['workflow_runs'], key=lambda r: r['run_number'])
    prefix = f"verify #{pr['number']} main {base} "
    require(latest['display_title'].startswith(prefix) and latest['head_sha'] == head
            and latest['run_attempt'] == 1 and latest['conclusion'] == 'success')
    tested = latest['display_title'][len(prefix):].split()[0]
    require(re.fullmatch('[0-9a-f]{40}', tested))
    merge = api('git/commits/' + tested)
    require([p['sha'] for p in merge['parents']] == [base, head] and merge['tree']['sha'] == commit['tree']['sha'])
    page = api(f"actions/runs/{latest['id']}/attempts/1/jobs?per_page=100")
    require(page['total_count'] == len(page['jobs']))
    for name in ('release', 'ci', 'pr-gate'):
        job, = [j for j in page['jobs'] if j['name'] == name]
        require(job['conclusion'] == 'success' and job['runner_id'] > 0 and job['head_sha'] == head)
        if name == 'pr-gate':
            require('Validate selected jobs' in steps(job))


def signed_source(run):
    tag = api('git/tags/' + OBJECT)
    require(tag['sha'] == OBJECT and tag['tag'] == TAG and tag['object']['sha'] == SHA
            and sha(tag['message']) == PIN['signed'])
    # Original signature and approval were verified by the pinned push. Recheck the
    # signature against its original times, without claiming main is still the tag.
    domain, body, sig = tag['message'].strip().split('.')
    data = base64.b64decode(body, validate=True)
    doc = json.loads(data)
    require(domain == registry_receipt.DOMAIN and data == registry_receipt.payload(
        SHA, TREE, '20cdef1cae9d2b80b16b16f7cabfec945bd8b15e', 52124639150, 'luckievan',
        doc['recipient'], '', doc['issued']))
    require(doc['issued'] <= datetime.fromisoformat(tag['tagger']['date']).timestamp()
            <= datetime.fromisoformat(run['created_at']).timestamp() <= doc['issued'] + registry_receipt.TTL)
    signer = os.environ['SIGNER']
    require(re.fullmatch('ssh-ed25519 [A-Za-z0-9+/=]+', signer) and doc['tool'] == os.environ['TOOL_PIN'])
    with tempfile.TemporaryDirectory() as tmp:
        allowed, signature = Path(tmp)/'allowed', Path(tmp)/'sig'
        allowed.write_text('publisher ' + signer + '\n')
        signature.write_bytes(base64.b64decode(sig, validate=True))
        subprocess.run(['ssh-keygen', '-Y', 'verify', '-f', allowed, '-I', 'publisher',
                        '-n', domain, '-s', signature], input=data, check=True, capture_output=True)
    return doc['recipient']


def guard():
    e = os.environ
    require(e['GITHUB_WORKFLOW_REF'] == REPO + '/' + ENTRY + '@' + REF)
    require(e['GITHUB_REPOSITORY_ID'] == str(RID) and e['GITHUB_SHA'] == SHA and e['GITHUB_REF'] == REF
            and e['GITHUB_REF_PROTECTED'] == 'true' and e['GITHUB_JOB'] == 'recover-246'
            and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch' and e['GITHUB_RUN_ATTEMPT'] == '1'
            and e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['RUNNER_OS'] == 'Linux'
            and e['RUNNER_ARCH'] == 'X64' and e['GITHUB_ACTOR'] == e['GITHUB_TRIGGERING_ACTOR'] == 'luckievan')
    require(api('git/ref/tags/' + TAG)['object']['sha'] == OBJECT
            and api('branches/main')['commit']['sha'] == e['CONTROL'])
    return int(e['GITHUB_RUN_ID'])


def admit():
    rid = guard()
    control = os.environ['CONTROL']
    require(subprocess.check_output(['git','rev-parse','HEAD'], text=True).strip() == control)
    current = api(f'actions/runs/{rid}')
    execution(current, control, 'workflow_dispatch')
    require(current['id'] == rid and current['status'] == 'in_progress' and rid != RUN
            and api('collaborators/luckievan/permission')['permission'] == 'admin')
    control_commit(control)
    item, names = exact_release()
    claims = previous_claims(rid)
    require(not any('Recover asset ' + name in claims for name in FILES.keys() - names)
            and not (item['draft'] and 'Recover GitHub 246' in claims))
    return signed_source(original())


def context(role):
    if role == 'protocol':
        digests = {'candidate.tgz': PIN['protocol']}
    else:
        names = ('release.json', 'SHA256SUMS') if role == 'metadata' else local_delivery.delivery_roles()[role]
        digests = {name: FILES[name] for name in names}
    return dict(repository=RID, run=str(RUN), tag=REF, attempt=1, sha=SHA, build='246',
                role=role, contract=candidate.contract(role), digests=digests)


def root():
    return Path(os.environ['RUNNER_TEMP']) / 'recovery-246'


def restore():
    recipient = admit()
    target = root()
    target.mkdir(mode=0o700)
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        binary = exchange.install(folder)
        require(exchange.public_recipient(binary) == recipient)
        for role, packet in PIN['packets'].items():
            exchange.restore_packet(context(role), packet['receipt'], target, binary, folder)
    # The regular verifier regenerates metadata. Run on a separate view and
    # never substitute regenerated files for either sealed original.
    with tempfile.TemporaryDirectory() as tmp:
        for name in FILES:
            if name.endswith('.zip'):
                os.link(target / name, Path(tmp) / name)
        consumer_package.verify_release(Path(tmp), SHA, identity(TAG[1:], 246))
        for name in ('release.json', 'SHA256SUMS'):
            require(exchange.digest(Path(tmp) / name) == FILES[name])
    verify_protocol()


def verify_protocol():
    tar = root() / 'candidate.tgz'
    require(exchange.digest(tar) == PIN['protocol'])
    require(protocol_package.validate_archive(tar, str(RUN), 246, TAG[1:], Path('original').resolve())
            == (TAG[1:], 'latest'))
    return tar


def verify_web():
    archive = root() / web_first.ARCHIVE
    require(exchange.digest(archive) == FILES[archive.name])
    ctx = dict(context('web'), packet=PIN['packets']['web']['receipt'], package=web_first.WEB,
               version=TAG[1:], distTag='latest', integrity=PIN['web_integrity'])
    require(sha(json.dumps(ctx, sort_keys=True, separators=(',', ':'))) == PIN['web_proof'])
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        source = folder / 'source'
        info = web_first.prepare_package(archive, source, SHA)
        require(info['version'] == TAG[1:] and info['buildNumber'] == 246)
        path = folder / 'registry.tgz'
        web_first.download(ctx, PIN['web_integrity'], path, PIN['web_bytes'])
        web_first.consume(folder / 'installed', path, source, ctx)


def previous_claims(rid):
    # Each potentially mutating operation has its own Actions step. A started
    # step is a write intent, even if the runner died before the response.
    page = api(f'actions/workflows/sdk-preview-release.yml/runs?branch={TAG}&per_page=100')
    require(page['total_count'] == len(page['workflow_runs']))
    ids = {r['id'] for r in page['workflow_runs']}
    require(len(ids) == page['total_count'] and {RUN, rid} <= ids)
    expected = {'Recover asset ' + name for name in FILES} | {'Recover GitHub 246', 'Recover Protocol 246'}
    claimed = set()
    for r in page['workflow_runs']:
        if r['id'] in (RUN, rid):
            continue
        execution(r, os.environ['CONTROL'], 'workflow_dispatch')
        require(r['status'] == 'completed' and r['conclusion'] in ('failure', 'cancelled'))
        job, = [j for j in jobs(r['id']) if j['name'] == JOB]
        require(job.get('status') == 'completed' and job.get('conclusion') in
                ('success', 'failure', 'cancelled', 'timed_out'))
        history = [s for s in job.get('steps') or [] if s['name'] in expected]
        require(len(history) == len(expected) and {s['name'] for s in history} == expected)
        for step in history:
            require(step.get('status') == 'completed' and step.get('conclusion') in
                    ('skipped', 'success', 'failure', 'cancelled', 'timed_out'))
            if step['conclusion'] != 'skipped':
                claimed.add(step['name'])
    return claimed


def ready():
    rid = guard()
    verify_web()
    claims = previous_claims(rid)
    (root() / 'claims').write_text(json.dumps(sorted(claims)))
    protocol_state(claims)


def protocol_state(claims):
    item = protocol_registry.get_json('view', protocol_registry.NAME + '@' + TAG[1:], 'name', 'version', 'dist.integrity')
    if item is None:
        require('Recover Protocol 246' not in claims)
        registry = web_first.registry
        require(registry.inspect(registry.PROTOCOL, TAG[1:], False, registry.get) == 'available')
        parent = protocol_registry.get_json('view', protocol_registry.NAME, 'name', 'versions', 'dist-tags')
        require(parent['name'] == protocol_registry.NAME and parent['dist-tags']['latest'] == '2.10.11'
                and isinstance(parent['versions'], list) and TAG[1:] not in parent['versions']
                and TAG[1:] not in parent['dist-tags'].values())
        return False
    require(item['name'] == protocol_registry.NAME and item['version'] == TAG[1:]
            and item['dist.integrity'] == protocol_registry.integrity(verify_protocol())
            and protocol_registry.get_json('view', protocol_registry.NAME, 'dist-tags')['latest'] == TAG[1:])
    return True


def upload(path):
    conn = http.client.HTTPSConnection('uploads.github.com', timeout=300)
    try:
        headers = {'Authorization': 'Bearer ' + os.environ['GH_TOKEN'], 'User-Agent': 'axiom-recovery',
                   'Content-Type': 'application/octet-stream', 'Content-Length': str(path.stat().st_size)}
        with path.open('rb') as src:
            conn.request('POST', f'/repos/{REPO}/releases/{DRAFT}/assets?name={path.name}', src, headers)
        conn.getresponse().read()
    finally:
        conn.close()


def reconcile(key, claims):
    item, names = exact_release()
    if key == 'public':
        require(names == set(FILES))
        if not item['draft']:
            return
        local_delivery.verify_draft(item, root(), TAG)
        claim = 'Recover GitHub 246'
        args = ['--method', 'PATCH', f'repos/{REPO}/releases/{DRAFT}', '-F', 'draft=false',
                '-F', 'prerelease=false', '-f', 'make_latest=true']
    else:
        require(key in FILES)
        if key in names:
            return
        path = root() / key
        require(item['draft'] and not path.is_symlink() and exchange.digest(path) == FILES[key])
        claim = 'Recover asset ' + key
        args = None
    require(claim not in claims)
    try:
        if args:
            subprocess.run(['gh', 'api', *args], check=True, timeout=300, stdout=subprocess.DEVNULL)
        else:
            upload(path)
    except (subprocess.SubprocessError, OSError, http.client.HTTPException):
        pass
    for delay in (0, 1, 2, 4, 8):
        time.sleep(delay)
        after, current = exact_release()
        require(names <= current)
        if (not after['draft'] if key == 'public' else key in current):
            return
    raise ValueError('Uncertain recovery write')


def protocol(claims):
    item, names = exact_release()
    require(not item['draft'] and names == set(FILES))
    verify_web()
    tar = verify_protocol()
    if not protocol_state(claims):
        protocol_registry.publish_exact(tar, TAG[1:], 'latest')
    require(protocol_state(claims))


def downstream(run_id, control):
    require(run_id != RUN)
    recovery = api(f'actions/runs/{run_id}')
    execution(recovery, control, 'workflow_dispatch')
    require(recovery['id'] == run_id and recovery['conclusion'] == 'success'
            and api('branches/main')['commit']['sha'] == control
            and api('git/ref/tags/' + TAG)['object']['sha'] == OBJECT)
    job, = [j for j in jobs(run_id) if j['name'] == JOB]
    require(job['conclusion'] == 'success' and job['runner_id'] > 0 and
            {'Verify original 52130757805 and restore 246', 'Verify Web 246', 'Recover GitHub 246',
             'Recover Protocol 246', 'Remove recovery workspace'} <= steps(job))
    require(not exact_release()[0]['draft'])
    return 246


if __name__ == '__main__':
    operation, = sys.argv[1:]
    if operation == 'restore':
        restore()
    elif operation == 'ready':
        ready()
    else:
        guard()
        prior = json.loads((root() / 'claims').read_text())
        if operation == 'protocol':
            protocol(prior)
        else:
            reconcile(operation, prior)
