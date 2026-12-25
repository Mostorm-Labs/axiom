"""Produce a signed, single-use annotated-tag message. Never creates or pushes a ref."""
import argparse
import base64
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import registry_preflight as registry

REPO, RID = 'Mostorm-Labs/axiom', 1306396623
ENTRY = '.github/workflows/sdk-preview-release.yml'
DOMAIN = 'axiom-registry-v1'
TTL = 3600


def require(ok):
    if not ok:
        raise ValueError('Unverified registry receipt')


def api(path):
    return json.loads(subprocess.check_output(['gh', 'api', 'repos/' + REPO + '/' + path], text=True))


def tool_digest():
    return hashlib.sha256(b''.join(hashlib.sha256((HERE / name).read_bytes()).digest()
                                   for name in ('registry_receipt.py', 'registry_preflight.py',
                                                'registry_reader.cjs'))).hexdigest()


def tested(sha, test_sha, run_id):
    """Compare the tested PR merge, its parents and gate to the actual merge."""
    require(re.fullmatch('[0-9a-f]{40}', sha) and re.fullmatch('[0-9a-f]{40}', test_sha)
            and type(run_id) is int and run_id > 0)
    main = api('git/commits/' + sha)
    candidate = api('git/commits/' + test_sha)
    parents = [p['sha'] for p in main['parents']]
    tree = main['tree']['sha']
    require(main['sha'] == sha == api('branches/main')['commit']['sha']
            and candidate['sha'] == test_sha and candidate['tree']['sha'] == tree
            and len(parents) == 2 and parents == [p['sha'] for p in candidate['parents']])
    run = api(f'actions/runs/{run_id}')
    require(run['id'] == run_id and run['repository']['id'] == run['head_repository']['id'] == RID
            and run['event'] == 'pull_request' and run['head_sha'] == parents[1]
            and run['path'] == '.github/workflows/pr-gate.yml'
            and run['status'] == 'completed' and run['conclusion'] == 'success')
    # GitHub clears pull_requests after merge. The signer also pins the tested
    # synthetic merge object, whose *ordered* parents and tree must all match.
    if run['pull_requests']:
        pr, = run['pull_requests']
        require(pr['base']['ref'] == 'main' and pr['base']['repo']['id'] == pr['head']['repo']['id'] == RID
                and pr['base']['sha'] == parents[0] and pr['head']['sha'] == parents[1])
    jobs = api(f'actions/runs/{run_id}/jobs?per_page=100')
    gate, = [j for j in jobs['jobs'] if j['name'] == 'pr-gate']
    require(jobs['total_count'] == len(jobs['jobs']) and gate['conclusion'] == 'success'
            and gate['runner_id'] > 0 and gate['steps'] and gate['head_sha'] == parents[1])
    return tree


def payload(sha, tree, tested_sha, run_id, actor, recipient, first, issued):
    packages = registry.coordinates()
    require(re.fullmatch('age1[a-z0-9]{58}', recipient) and type(issued) is int)
    entries = first.split(',') if first else []
    require(len(entries) == len(set(entries)) and set(entries) <= {
        n + '@' + packages[n] for n in (registry.PROTOCOL, registry.MCP)})
    return json.dumps(dict(repository=RID, sha=sha, tree=tree, tested=tested_sha, checks=run_id,
                           tag='v' + packages[registry.WEB], actor=actor, recipient=recipient, issued=issued,
                           tool=tool_digest(), packages=packages, first=first),
                      sort_keys=True, separators=(',', ':')).encode()


def sign(data, public_key):
    # The local agent holds the private key. Only a public key file is accepted here.
    require(public_key.name.endswith('.pub'))
    return subprocess.check_output(['ssh-keygen', '-Y', 'sign', '-n', DOMAIN, '-f', public_key],
                                   input=data, stderr=subprocess.DEVNULL)


def verify(message, signer, pin, sha, actor, tag, created, tagged):
    prefix, encoded, signature = message.strip().split('.')
    require(prefix == DOMAIN and re.fullmatch(r'ssh-ed25519 [A-Za-z0-9+/=]+', signer)
            and pin == tool_digest())
    data = base64.b64decode(encoded, validate=True)
    with tempfile.TemporaryDirectory() as directory:
        allowed = Path(directory) / 'allowed'
        allowed.write_text('publisher ' + signer + '\n')
        sig = Path(directory) / 'signature'
        sig.write_bytes(base64.b64decode(signature, validate=True))
        subprocess.run(['ssh-keygen', '-Y', 'verify', '-f', allowed, '-I', 'publisher',
                        '-n', DOMAIN, '-s', sig], input=data, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    doc = json.loads(data)
    require(doc['tag'] == tag and doc['issued'] <= tagged <= created <= doc['issued'] + TTL)
    tree = tested(sha, doc['tested'], doc['checks'])
    require(data == payload(sha, tree, doc['tested'], doc['checks'], actor, doc['recipient'],
                            doc['first'], doc['issued']))
    return doc


def verify_push(e):
    tag, sha, actor = e['GITHUB_REF_NAME'], e['GITHUB_SHA'], e['GITHUB_ACTOR']
    require(e['GITHUB_REPOSITORY_ID'] == str(RID) and e['GITHUB_REF_PROTECTED'] == 'true'
            and e['GITHUB_EVENT_NAME'] == 'push' and e['GITHUB_RUN_ATTEMPT'] == '1'
            and e['GITHUB_REF'] == 'refs/tags/' + tag and tag == 'v' + registry.coordinates()[registry.WEB])
    ref = api('git/ref/tags/' + tag)['object']
    require(ref['type'] == 'tag')
    obj = api('git/tags/' + ref['sha'])
    require(obj['tag'] == tag and obj['sha'] == ref['sha'] and obj['object']['type'] == 'commit'
            and obj['object']['sha'] == sha)
    runs = api('actions/workflows/sdk-preview-release.yml/runs?event=push&head_sha=' + sha)
    require(runs['total_count'] == 1)
    run, = runs['workflow_runs']
    require(str(run['id']) == e['GITHUB_RUN_ID'] and run['head_branch'] == tag and run['head_sha'] == sha
            and run['path'] == ENTRY and run['run_attempt'] == 1 and run['event'] == 'push'
            and run['actor']['login'] == run['triggering_actor']['login'] == actor)
    return verify(obj['message'], e['SIGNER'], e['TOOL_PIN'], sha, actor, tag,
                  datetime.fromisoformat(run['created_at']).timestamp(),
                  datetime.fromisoformat(obj['tagger']['date']).timestamp())


def local_check(first):
    # Use npm's own authenticated client outside any project. Only return sanitized metadata.
    npm = Path(shutil.which('npm')).resolve()
    require(npm.name == 'npm-cli.js')
    with tempfile.TemporaryDirectory() as directory:
        def read(path):
            raw = subprocess.check_output([shutil.which('node'), HERE / 'registry_reader.cjs', npm, path],
                                          cwd=directory, stderr=subprocess.DEVNULL, timeout=30,
                                          env={'HOME': os.environ['HOME'], 'PATH': os.environ['PATH']})
            return json.loads(raw)
        results = registry.check(registry.coordinates(), first, read)
        require(len(results) == 8 and all(s in ('available', 'first creation') for s in results.values()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--verify-push', action='store_true')
    parser.add_argument('--pin', action='store_true')
    parser.add_argument('--tested-merge')
    parser.add_argument('--checks', type=int)
    parser.add_argument('--recipient')
    parser.add_argument('--first', default='')
    parser.add_argument('--public-key', type=Path)
    args = parser.parse_args()
    if args.pin:
        print(tool_digest())
    elif args.verify_push:
        doc = verify_push(os.environ)
        with open(os.environ['GITHUB_OUTPUT'], 'a') as out:
            print('first=' + doc['first'], file=out)
            print('recipient=' + doc['recipient'], file=out)
    else:
        def git(*args):
            return subprocess.check_output(['git', *args], cwd=HERE, text=True).strip()
        sha = git('rev-parse', 'HEAD')
        require(not git('status', '--porcelain') and git('rev-parse', 'HEAD^{tree}') ==
                tested(sha, args.tested_merge, args.checks))
        actor = json.loads(subprocess.check_output(['gh', 'api', 'user']))['login']
        local_check(args.first)
        require(api('branches/main')['commit']['sha'] == sha)
        data = payload(sha, git('rev-parse', 'HEAD^{tree}'), args.tested_merge, args.checks,
                       actor, args.recipient, args.first, int(time.time()))
        print('.'.join([DOMAIN, base64.b64encode(data).decode(),
                        base64.b64encode(sign(data, args.public_key)).decode()]))


if __name__ == '__main__':
    main()
