"""Stage an automatic public batch manifest after the existing verifier succeeds.

The workflow supplies only already-verified digest output; no signing key or
publication credential is needed. This shadow step does not publish anything.
"""
from tools.ci import changelist
from tools.release import candidate_refs
import json
import os
from pathlib import Path
import re
import shutil
import sys

from tools.release import batch_manifest, package_inventory


def stage(environ):
    sha, ref = environ['GITHUB_SHA'], environ['GITHUB_REF']
    version = candidate_refs.version_of(ref)
    run, attempt, build = (int(environ[name]) for name in
                           ('GITHUB_RUN_ID', 'GITHUB_RUN_ATTEMPT', 'GITHUB_RUN_NUMBER'))
    if (environ['GITHUB_EVENT_NAME'] not in ('push', 'workflow_dispatch') or environ['GITHUB_JOB'] != 'verify-release'
            or environ['GITHUB_REPOSITORY'] != 'Mostorm-Labs/axiom'
            or environ['GITHUB_REPOSITORY_ID'] != '1306396623'
            or environ['AXIOM_BUILD_NUMBER'] != str(build) or attempt < 1
            or environ['RUNNER_ENVIRONMENT'] != 'github-hosted' or environ['RUNNER_OS'] != 'Linux'
            or not re.fullmatch(r'[1-9][0-9]*', environ['GITHUB_RUN_ID'])):
        raise ValueError('Invalid manifest staging context')
    identity = dict(repository_id=1306396623, event=environ['GITHUB_EVENT_NAME'], actor=environ['GITHUB_ACTOR'],
                    actor_id=int(environ['GITHUB_ACTOR_ID']), triggering_actor=environ['GITHUB_TRIGGERING_ACTOR'],
                    authorized=True, attempt=attempt, run=run, build=build, sha=sha,
                    main_contains_sha=True, tag_sha=sha, ref=ref, version=version)
    if '-rc.' in ref:
        identity['changelist'] = changelist.at(sha, version, 'full').body
    delivery = json.loads(environ['DELIVERY_FILES'])
    expected = package_inventory.EXPECTED | {'SHA256SUMS', 'release.json'}
    source = delivery['files']
    digests = {name: source[name] for name in expected}
    if set(source) - expected - {'axiom-mcp.tgz'}:
        raise ValueError('Unexpected verified delivery files')
    root = Path(environ['RUNNER_TEMP'])
    if not root.is_absolute() or not root.is_dir() or root.is_symlink():
        raise ValueError('Invalid runner temp')
    target_dir = root / ('axiom-batch-' + str(run))
    target_dir.mkdir(mode=0o700)
    output = target_dir / batch_manifest.NAME
    try:
        batch_manifest.write_verified(Path('out/verified'), output, identity=identity, digests=digests, expected=expected)
        return output
    except Exception:
        shutil.rmtree(target_dir)
        raise


def main():
    output = stage(os.environ)
    with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as stream:
        print('manifest=' + str(output), file=stream)
    print('Staged automatic verified batch manifest')


if __name__ == '__main__':
    try:
        main()
    except Exception:
        sys.exit('Cannot stage verified batch manifest')
