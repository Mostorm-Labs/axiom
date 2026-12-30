"""One operator-authorized continuation, run in a clean trusted base checkout."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from tools.release.trusted_pin import FILES, REPO, api, configure, git, require
from tools.release.version_pr import ROTATION, evidence, identity, rotation


def check_workflows(base, target, tag):
    # No changes to check logic or environment selection beyond the exact
    # substitutions reviewed as part of the version bump.
    require(not git('diff', '--name-only', base, target, '--', 'tools/release', ':!tools/release/tests'))
    old = json.loads(git('cat-file', 'blob', base + ':sdk/version.json'))['version']
    new = tag[1:]
    if old == new:
        changed = git('diff', '--no-renames', '--name-only', base, target).decode().splitlines()
        require(set(changed) == set(ROTATION))

        def snapshot(ref):
            for path in ROTATION:
                require(git('ls-tree', ref, '--', path).startswith(b'100644 blob '))
            return {path: git('cat-file', 'blob', ref + ':' + path).decode() for path in ROTATION}

        rotation(new, snapshot(base), snapshot(target))
        return
    before, after = old.replace('.', ''), new.replace('.', '')
    require(before != after)
    paths = {'.github/workflows/' + name + '.yml' for name in
             ('sdk-preview-release', 'sdk-execute', 'sdk-route', 'rn-execute')}
    require(set(git('diff', '--name-only', base, target, '--', '.github').decode().splitlines()) <= paths | {'.github/routing/README.md'})

    def blob(ref, path):
        require(git('ls-tree', ref, '--', path).startswith(b'100644 blob '))
        return git('cat-file', 'blob', ref + ':' + path).decode()

    def slot(ref, suffix):
        name, = re.findall(r'^      (AXIOM_XFER_' + suffix + r'_[A-F0-9]{32}):$',
                           blob(ref, '.github/workflows/sdk-execute.yml'), re.M)
        return name

    previous, current = slot(base, before), slot(target, after)
    require(previous[-32:] != current[-32:])

    def rotate(text):
        expected = text.replace(previous, current).replace('refs/tags/v' + old, 'refs/tags/' + tag)
        for role in ('release', 'transfer', 'verify'):
            prefix = 'axiom-' + role + '-'
            expected = expected.replace(prefix + before, prefix + after)
        return expected

    for path in paths:
        original = blob(base, path)
        if path.endswith('/sdk-execute.yml'):
            # The source exclusion and final recovery job belong to Build 246.
            # Split only the trusted base. Compare the entire candidate byte for byte.
            header, jobs = original.split('\njobs:\n')
            source, jobs = jobs.split('\n  regression-proof:\n')
            ordinary, recovery = jobs.split('\n  recover-246:\n')
            require(source.startswith('  source:\n') and 'refs/tags/v2.10.12' in source)
            header = rotate(header)
            if old == '2.10.12':
                # Declare the environment-only recovery reference without forwarding it.
                required = f"      {current}:\n        required: true\n"
                optional = f"      {previous}:\n        required: false\n"
                require(header.count(required) == 1 and recovery.count('secrets.' + previous) == 1)
                header = header.replace(required, required + optional)
            expected = (header + '\njobs:\n' + source + '\n  regression-proof:\n'
                        + rotate(ordinary) + '\n  recover-246:\n' + recovery)
        else:
            expected = rotate(original)
        require(blob(target, path) == expected)


def fetch(target, base, tag):
    require(re.fullmatch('[a-f0-9]{40}', target))
    require(git('rev-parse', 'HEAD').decode().strip() == base and not git('status', '--porcelain'))
    git('fetch', '--no-tags', '--no-write-fetch-head', 'https://github.com/' + REPO + '.git', 'refs/heads/main')
    require(git('rev-parse', target + '^1').decode().strip() == base)
    check_workflows(base, target, tag)


def create_tag(tag, sha, message):
    # Create-only ref. A lost response is never retried, force-updated or deleted.
    obj = api('git/tags', dict(tag=tag, message=message, object=sha, type='commit'))
    require(obj['tag'] == tag and obj['object']['sha'] == sha and obj['message'].strip() == message)
    ref = 'refs/tags/' + tag
    api('git/refs', dict(ref=ref, sha=obj['sha']))
    require(api('git/ref/tags/' + tag)['object']['sha'] == obj['sha'])


def signed_message(args, target):
    # Import only the three tools from the independently reviewed commit. All
    # version-specific files are read as data. No checkout, hooks or PR imports.
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        for name in FILES:
            path = 'tools/release/' + name
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            (root / path).write_bytes(git('cat-file', 'blob', args.reviewed + ':' + path))
        for path in ('sdk/version.json', 'sdk/release-plan.json', 'sdk/web/package.json',
                     'sdk/protocol/package.json', '.github/workflows/sdk-preview-release.yml',
                     '.github/workflows/sdk-execute.yml'):
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            (root / path).write_bytes(git('cat-file', 'blob', target + ':' + path))
        # Keep the signing agent and npm client on the trusted host.
        code = """
import sys, time, base64
from pathlib import Path
sys.path.insert(0, str(Path('tools/release').resolve()))
import registry_receipt as r
target, tested, checks, recipient, key, tag = sys.argv[1:]
actor = 'luckievan'
packages = r.registry.coordinates()
r.require(packages == {r.registry.WEB: tag[1:], r.registry.PROTOCOL: tag[1:]})
tree = r.tested(target, tested, int(checks))
r.check_controls(actor, recipient, Path(key))
r.local_check('')
r.require(r.api('branches/main')['commit']['sha'] == target)
data = r.payload(target, tree, tested, int(checks), actor, recipient, '', int(time.time()))
print('.'.join([r.DOMAIN, base64.b64encode(data).decode(), base64.b64encode(r.sign(data, Path(key))).decode()]))
"""
        return subprocess.check_output([sys.executable, '-I', '-B', '-c', code, target, args.tested,
                                        str(args.checks), args.recipient, str(args.public_key.resolve()), args.tag],
                                       cwd=root, text=True, stderr=subprocess.DEVNULL).strip()


def resume(args):
    for _ in range(240):
        pr = api(f'pulls/{args.pr}')
        identity(pr, args.tag[1:])
        require(pr['number'] == args.pr and pr['head']['sha'] == args.head and pr['base']['sha'] == args.base)
        if pr['merged']:
            break
        require(pr['state'] == 'open')
        time.sleep(30)
    else:
        raise TimeoutError
    target = pr['merge_commit_sha']
    fetch(target, args.base, args.tag)

    def confirm():
        base, merged = evidence(target, args.tested, args.checks, args.tag[1:])
        require(base == args.base and merged['number'] == args.pr and merged['head']['sha'] == args.head)

    confirm()
    configure(args.reviewed, target, args.tag, args.create_for, args.tested, args.checks)
    message = signed_message(args, target)
    confirm()
    create_tag(args.tag, target, message)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for item in ('head', 'base', 'tested', 'reviewed', 'recipient', 'tag'):
        parser.add_argument('--' + item, required=True)
    parser.add_argument('--public-key', type=Path, required=True)
    parser.add_argument('--checks', type=int, required=True)
    parser.add_argument('--pr', type=int, required=True)
    parser.add_argument('--create-for')
    parser.add_argument('--authorize-tag', required=True)
    args = parser.parse_args()
    try:
        require(not os.getenv('CI') and not os.getenv('GITHUB_ACTIONS') and args.authorize_tag == args.tag
                and re.fullmatch(r'v[0-9]+\.[0-9]+\.[0-9]+', args.tag))
        resume(args)
    except Exception:
        sys.exit('Continuation stopped. Reconcile the signed tag and original run before any further action.')
