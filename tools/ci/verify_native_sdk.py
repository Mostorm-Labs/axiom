#!/usr/bin/env python3
"""Compile an unpublishable native SDK check for this PR workflow attempt."""

import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO))
from tools.release.build_native_sdk import TARGETS, _compile_install


def verify(target, env, repo=REPO):
    if (env.get('GITHUB_ACTIONS') != 'true' or env.get('GITHUB_EVENT_NAME') != 'pull_request'
            or env.get('AXIOM_BUILD_NUMBER') != '0'):
        raise ValueError('native verification is restricted to unqualified PR builds')
    run_id, attempt, revision = (env.get('GITHUB_RUN_ID', ''), env.get('GITHUB_RUN_ATTEMPT', ''),
                                 env.get('GITHUB_SHA', ''))
    if (not re.fullmatch(r'[1-9][0-9]*', run_id) or not re.fullmatch(r'[1-9][0-9]*', attempt)
            or not re.fullmatch(r'[0-9a-f]{40}', revision) or target not in TARGETS):
        raise ValueError('missing PR verification identity')
    actual = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=repo, text=True).strip()
    if actual != revision:
        raise ValueError('PR verification checkout does not match the workflow revision')
    directory = repo / 'out' / ('ci-native-build-' + target)
    output = repo / 'out' / ('ci-native-install-' + target)
    _compile_install(target, directory, output, env.get('ANDROID_NDK_HOME'))
    if (output / 'native-manifest.json').exists():
        raise ValueError('PR verification must not produce publishable provenance')
    evidence = {'format': 'axiom-ci-native-verification-v1', 'target': target,
                'source_revision': revision, 'run_id': run_id, 'run_attempt': attempt,
                'qualification': 'NOT_QUALIFIED',
                'files': {p.relative_to(output).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                          for p in output.rglob('*') if p.is_file()}}
    path = repo / 'out' / ('ci-native-evidence-' + target + '.json')
    path.write_text(json.dumps(evidence, indent=2) + '\n')
    return evidence


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('usage: verify_native_sdk.py TARGET')
    print(json.dumps(verify(sys.argv[1], os.environ)))
