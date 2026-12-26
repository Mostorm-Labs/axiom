"""One publication-only recovery. No build, alternate store or caller-supplied archive."""
import base64
import collections
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
from datetime import datetime

from tools.release import candidate, exchange, local_delivery as delivery, protocol_package
from tools.release import registry_preflight as registry, registry_receipt as signed, web_first
from tools.release.version_identity import identity

RUN, BUILD, RELEASE = 51917728750, 241, 498199641
VERSION = '2.10.8'
TAG = 'v' + VERSION
REF = 'refs/tags/' + TAG
SHA = 'fff43c1099517aac6f93016fc90abe20cea18f6c'
OBJECT = '89bd83ead068d32bb7d133b84116fa5b8e389b98'
DOMAIN = 'axiom-six-241-v1'
# Independent digest of the six Actions receipts, 17 original file hashes,
# signed tag message and installed Web tarball. Never accept a replacement source.
PIN = '88cd255889111ce6f672779e8db127eef94ef0832753dafec329167aff506434'
WEB_HASH = '0d18dc58a52c813ce7f311cf61b1bf7e6fea06b29b5179e3e79c90f567b37107'
FIRST = registry.PROTOCOL + '@' + VERSION
RN = tuple(registry.RN + suffix for suffix in ('', '-ios', '-android', '-macos', '-windows'))
TARGETS = (*RN, registry.PROTOCOL)
ROOT = Path(__file__).resolve().parents[2]
ORIGINAL = ROOT.parent / 'original'
api = signed.api


def require(ok):
    if not ok:
        raise ValueError('Invalid Build 241 recovery proof')


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(',', ':')).encode()


def file_name(name):
    require(name in TARGETS)
    return 'candidate.tgz' if name == registry.PROTOCOL else name[1:].replace('/', '-') + '-' + VERSION + '.tgz'


def verify_signature(message, domain, key):
    prefix, encoded, signature = message.strip().split('.')
    require(prefix == domain and re.fullmatch(r'ssh-ed25519 [A-Za-z0-9+/=]+', key))
    data = base64.b64decode(encoded, validate=True)
    with tempfile.TemporaryDirectory() as folder:
        allowed = Path(folder) / 'allowed'
        allowed.write_text('publisher ' + key + '\n')
        sig = Path(folder) / 'signature'
        sig.write_bytes(base64.b64decode(signature, validate=True))
        subprocess.run(['ssh-keygen', '-Y', 'verify', '-f', allowed, '-I', 'publisher', '-n', domain,
                        '-s', sig], input=data, check=True, capture_output=True, timeout=15, env={})
    value = json.loads(data)
    require(canonical(value) == data)
    return value


def scope(e):
    expected = dict(GITHUB_REPOSITORY=signed.REPO, GITHUB_REPOSITORY_ID=str(signed.RID),
                    GITHUB_REF=REF, GITHUB_REF_PROTECTED='true', GITHUB_SHA=SHA, GITHUB_RUN_ATTEMPT='1',
                    GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_ACTOR='luckievan', GITHUB_TRIGGERING_ACTOR='luckievan',
                    GITHUB_WORKFLOW_REF=f'{signed.REPO}/{signed.ENTRY}@{REF}',
                    GITHUB_JOB='recover-241', RUNNER_ENVIRONMENT='github-hosted', RUNNER_OS='Linux',
                    RUNNER_ARCH='X64', CONTROL_REF=signed.REPO+'/.github/workflows/sdk-execute.yml@refs/heads/main')
    require(all(e.get(k) == v for k, v in expected.items()) and re.fullmatch('[1-9][0-9]*', e['GITHUB_RUN_ID'])
            and int(e['GITHUB_RUN_ID']) != RUN and re.fullmatch('[a-f0-9]{40}', e['CONTROL_SHA'])
            and registry.coordinates() == {p: VERSION for p in (registry.WEB, *TARGETS)})


def approval(e):
    revision, message = e['RECOVERY_APPROVAL'].split(':', 1)
    require(revision == SHA and e['TOOL_PIN'] == signed.tool_digest())
    doc = verify_signature(message, DOMAIN, e['SIGNER'])
    require(set(doc) == {'pin', 'sha', 'control', 'tested', 'checks', 'issued', 'private'}
            and doc['pin'] == PIN and doc['sha'] == SHA and doc['control'] == e['CONTROL_SHA']
            and type(doc['issued']) is int and 0 <= time.time() - doc['issued'] <= signed.TTL
            and set(doc['private']) == {file_name(n) for n in TARGETS}
            and all(re.fullmatch('[a-f0-9]{64}', h) for h in doc['private'].values()))
    return doc


def verify_run(run, jobs):
    require(run['id'] == RUN and run['head_sha'] == SHA and run['head_branch'] == TAG
            and run['path'] == signed.ENTRY and run['event'] == 'push' and run['run_number'] == BUILD
            and run['repository']['id'] == run['head_repository']['id'] == signed.RID
            and run['actor']['login'] == run['triggering_actor']['login'] == 'luckievan'
            and run['run_attempt'] == 1 and run['status'] == 'completed' and run['conclusion'] == 'failure')
    rows = jobs['jobs']
    require(jobs['total_count'] == len(rows) == len({j['id'] for j in rows}) == 72)
    require(all(j['run_id'] == RUN and j['run_attempt'] == 1 and j['head_sha'] == SHA
                and j['status'] == 'completed' and (j['conclusion'] == 'skipped' or
                  j['runner_id'] > 0 and j['runner_group_name'] == 'GitHub Actions' and j['steps']) for j in rows))
    require(collections.Counter(j['conclusion'] for j in rows) == dict(success=43, skipped=27, failure=2))
    failures = {j['id']: [s['number'] for s in j['steps'] if s['conclusion'] == 'failure']
                for j in rows if j['conclusion'] == 'failure'}
    require(failures == {160531341348: [9], 160531420306: [12]})
    for job, steps in {160517563131: [11], 160521561740: [2], 160521687415: [19, 28, 30, 36],
                       160521642580: [31, 32, 33, 42], 160521642545: [29, 42], 160521642556: [10, 13, 16],
                       160530480611: [4], 160530532082: [8, 12], 160530661642: [2],
                       160530699205: [11], 160530942272: [11, 14], 160531341423: [2]}.items():
        row, = [j for j in rows if j['id'] == job]
        require(row['conclusion'] == 'success' and set(steps) <=
                {s['number'] for s in row['steps'] if s['conclusion'] == 'success'})


def snapshot(doc, message):
    listing = api(f'actions/runs/{RUN}/artifacts?per_page=100')
    rows = listing['artifacts']
    require(len(rows) == listing['total_count'])
    packets = {}
    for role in ('apple', 'windows', 'winrn', 'metadata', 'web', 'protocol'):
        item, = [a for a in rows if a['name'] == f'axiom-{RUN}-1-{role}']
        source = item['workflow_run']
        require(item['expired'] is False and source['id'] == RUN and source['head_sha'] == SHA
                and source['repository_id'] == source['head_repository_id'] == signed.RID
                and re.fullmatch('sha256:[a-f0-9]{64}', item['digest']))
        packets[role] = str(item['id']) + ':' + item['digest'][7:]
    release = api('releases/tags/' + TAG)
    require(release['id'] == RELEASE and release['tag_name'] == TAG and release['draft'] is False
            and not release['prerelease'] and len(release['assets']) == 11)
    public = {a['name']: a['digest'].removeprefix('sha256:') for a in release['assets']
              if a['state'] == 'uploaded' and a['digest'].startswith('sha256:')}
    require(len(public) == 11 and not set(public).intersection(doc['private']))
    return dict(packets=packets, files={**public, **doc['private']}, web=WEB_HASH,
                tag=hashlib.sha256(message.strip().encode()).hexdigest())


def check_pin(snapshot):
    require(hashlib.sha256(canonical(snapshot)).hexdigest() == PIN)


def attest(e):
    doc = approval(e)
    signed.tested(doc['control'], doc['tested'], doc['checks'])
    require(api('git/commits/' + doc['control'])['parents'][0]['sha'] == SHA)
    ref = api('git/ref/tags/' + TAG)
    require(ref['ref'] == REF and ref['object']['type'] == 'tag' and ref['object']['sha'] == OBJECT)
    obj = api('git/tags/' + OBJECT)
    require(obj['tag'] == TAG and obj['sha'] == OBJECT and obj['object']['type'] == 'commit'
            and obj['object']['sha'] == SHA)
    run = api(f'actions/runs/{RUN}')
    verify_run(run, api(f'actions/runs/{RUN}/attempts/1/jobs?per_page=100'))
    # Check the historical receipt at issuance, not as authorization for a new tag.
    original = verify_signature(obj['message'], signed.DOMAIN, e['SIGNER'])
    tagged, created = [datetime.fromisoformat(x).timestamp() for x in (obj['tagger']['date'], run['created_at'])]
    require(original['issued'] <= tagged <= created <= original['issued'] + signed.TTL
            and original['packages'] == registry.coordinates() and original['first'] == FIRST
            and original['tool'] == signed.tool_digest() and original['sha'] == SHA
            and original['tag'] == TAG and original['repository'] == signed.RID)
    require(canonical(original) == signed.payload(
        SHA, '4f95867455395cffcb9b3c08e35568395b5c5184', 'b1243bbbab46d180e553bd936be941f11765d599',
        51916495931, 'luckievan', original['recipient'], FIRST, original['issued']))
    state = snapshot(doc, obj['message'])
    check_pin(state)
    return state, original['recipient']


def restore(state, recipient, dest):
    # Source bindings always refer to the real push, never to the repair workflow's number.
    check_pin(state)
    dest.mkdir(mode=0o700)
    os.environ['AXIOM_EXPECTED_RECIPIENT'] = recipient
    with tempfile.TemporaryDirectory() as scratch:
        scratch = Path(scratch)
        binary = exchange.install(scratch)
        exchange.verify_recipient(binary)
        for role in ('protocol', 'apple', 'winrn'):
            if role == 'protocol':
                names = {'candidate.tgz'}
            else:
                names = delivery.delivery_roles()[role] | delivery.rn_names(role, identity(VERSION, BUILD)).keys()
            files = {n: state['files'][n] for n in names}
            context = dict(repository=signed.RID, run=str(RUN), tag=REF, attempt=1, sha=SHA,
                           build=str(BUILD), role=role, contract=candidate.contract(role), digests=files)
            exchange.restore_packet(context, state['packets'][role], dest, binary, scratch)
            for name in names:
                if not name.endswith('.tgz'):
                    (dest / name).unlink()


def validate(state, dest, original):
    check_pin(state)
    require(subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=original, text=True).strip() == SHA)
    for name in TARGETS:
        path = dest / file_name(name)
        require(not path.is_symlink() and exchange.digest(path) == state['files'][path.name])
        if name == registry.PROTOCOL:
            protocol_package.validate_archive(path, str(RUN), BUILD, VERSION, original)
        else:
            delivery.check_tarball(path, name, SHA, identity(VERSION, BUILD))
        with tarfile.open(path, 'r:gz') as tar:
            package = json.load(tar.extractfile('package/package.json'))
            require(package['name'] == name and package['version'] == VERSION and package['buildNumber'] == BUILD
                    and package.get('private') is False and not package.get('scripts')
                    and package['publishConfig'] == dict(access='restricted', registry=web_first.URL+'/', tag='latest'))
            if name in RN[1:]:
                require(package['dependencies'][registry.RN] == VERSION)


def readback(name, responses, expected):
    # Compare both metadata views and the actual archive. Never follow an advertised URL.
    path = '/' + name.replace('/', '%2f')
    code, listing = responses[path]
    exact, entry = responses[path + '/' + VERSION]
    url = f'/{name}/-/{name.split("/")[1]}-{VERSION}.tgz'
    require(code == exact == 200 and listing['name'] == name and listing['dist-tags']['latest'] == VERSION)
    conn = http.client.HTTPSConnection(web_first.HOST, timeout=90)
    try:
        conn.request('GET', url, headers={'Authorization': 'Bearer '+os.environ['NODE_AUTH_TOKEN'],
                                          'Cache-Control': 'no-cache'})
        res = conn.getresponse()
        require(res.status == 200)
        h, sri, total = hashlib.sha256(), hashlib.sha512(), 0
        while data := res.read(1024 * 1024):
            total += len(data)
            require(total <= 128 * 1024 * 1024)
            h.update(data)
            sri.update(data)
    finally:
        conn.close()
    integrity = 'sha512-' + base64.b64encode(sri.digest()).decode()
    require(total > 0 and h.hexdigest() == expected)
    for item in (entry, listing['versions'][VERSION]):
        require(item['name'] == name and item['version'] == VERSION and item['buildNumber'] == BUILD
                and item['dist']['integrity'] == integrity and item['dist']['tarball'] == web_first.URL + url)


def check_target(name, expected):
    responses = {}

    def get(path):
        responses[path] = registry.get(path)
        return responses[path]

    status = registry.inspect(name, VERSION, name == registry.PROTOCOL, get)
    if status == 'occupied':
        readback(name, responses, expected)
        return 'identical'
    require(name in TARGETS and status == ('first creation' if name == registry.PROTOCOL else 'available'))
    if status == 'available':
        _, listing = responses['/' + name.replace('/', '%2f')]
        latest = listing['dist-tags']['latest']
        require(re.fullmatch(r'\d+\.\d+\.\d+', latest) and latest in listing['versions']
                and tuple(map(int, latest.split('.'))) < (2, 10, 8))
    return 'missing'


def put_once(name, path, expected):
    require(name in TARGETS and path.name == file_name(name) and not path.is_symlink())
    path = path.resolve(strict=True)
    require(exchange.digest(path) == expected)
    with tarfile.open(path, 'r:gz') as tar:
        manifest = tar.extractfile('package/package.json').read()
    cli = Path(shutil.which('npm')).resolve(strict=True)
    require(cli.name == 'npm-cli.js')
    result = subprocess.run([shutil.which('node'), ROOT/'tools/release/recover_241.cjs', cli, path, name, expected],
                            input=manifest, capture_output=True, timeout=240,
                            env={'NODE_AUTH_TOKEN': os.environ['NODE_AUTH_TOKEN']})
    require(result.returncode == 0)


def deliver(state, dest):
    check_pin(state)
    packages = registry.coordinates()
    require(packages == {name: VERSION for name in (registry.WEB, *TARGETS)})
    # Authenticate and check the whole batch before the first possible write.
    states = registry.check(packages, FIRST, registry.get)
    require(states[registry.WEB + '@' + VERSION] == 'occupied'
            and states[FIRST] in ('first creation', 'occupied')
            and all(states[name + '@' + VERSION] in ('available', 'occupied') for name in RN))
    require(check_target(registry.WEB, WEB_HASH) == 'identical')
    pending = set()
    for name in TARGETS:
        if check_target(name, state['files'][file_name(name)]) == 'missing':
            require(states[name + '@' + VERSION] != 'occupied')
            pending.add(name)
    for index, name in enumerate(TARGETS, 1):
        expected = state['files'][file_name(name)]
        if check_target(name, expected) == 'missing':
            require(name in pending)
            print(f'Coordinate {index}: one authorized attempt', flush=True)
            put_once(name, dest / file_name(name), expected)
            require(check_target(name, expected) == 'identical')
        print(f'Coordinate {index} verified from registry bytes', flush=True)


def unique_dispatch(e):
    listing = api(f'actions/workflows/sdk-preview-release.yml/runs?head_sha={SHA}&event=workflow_dispatch')
    require(listing['total_count'] == 1)
    run, = listing['workflow_runs']
    require(str(run['id']) == e['GITHUB_RUN_ID'] and run['status'] == 'in_progress'
            and run['event'] == 'workflow_dispatch' and run['head_branch'] == TAG and run['head_sha'] == SHA
            and run['path'] == signed.ENTRY and run['run_attempt'] == 1
            and run['repository']['id'] == run['head_repository']['id'] == signed.RID
            and run['actor']['login'] == run['triggering_actor']['login'] == 'luckievan')


def main(mode, e):
    scope(e)
    root = Path(e['RUNNER_TEMP']) / ('repair-241-' + e['GITHUB_RUN_ID'])
    dest = root / 'originals'
    record = root / 'proof.json'
    if mode in ('authorize', 'recheck'):
        unique_dispatch(e)
    if mode == 'authorize':
        state, recipient = attest(e)
        root.mkdir(mode=0o700)
        with record.open('xb') as out:
            out.write(canonical([state, recipient]))
        return
    state, recipient = json.loads(record.read_bytes())
    check_pin(state)
    if mode == 'restore':
        restore(state, recipient, dest)
    elif mode == 'check':
        validate(state, dest, ORIGINAL)
        (root / 'checked').write_text(exchange.digest(record))
    elif mode == 'recheck':
        require((root / 'checked').read_text() == exchange.digest(record))
        verify, authorized = attest(e)
        require(state == verify and recipient == authorized)
        (root / 'admitted').write_text(exchange.digest(record))
    elif mode == 'publish':
        marker = root / 'admitted'
        require(marker.read_text() == exchange.digest(record) and 0 <= time.time() - marker.stat().st_mtime < 120)
        marker.unlink()
        deliver(state, dest)
    else:
        raise ValueError('Unknown operation')


if __name__ == '__main__':
    try:
        main(sys.argv[1], os.environ)
    except (Exception, SystemExit):
        sys.exit('Recovery stopped. Inspect the last successful stage and read back before any decision.')
