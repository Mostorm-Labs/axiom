#!/usr/bin/env python3
"""Compile an unpublishable native SDK check for this CI workflow attempt."""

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


from tools.release.version_identity import unqualified_check


def verify(target, env, repo=REPO):
    reviewed = (env.get('GITHUB_ACTIONS') == 'true' and env.get('AXIOM_BUILD_NUMBER') == '0'
                and env.get('GITHUB_EVENT_NAME') == 'workflow_dispatch'
                and env.get('GITHUB_WORKFLOW_REF') ==
                'Mostorm-Labs/axiom/.github/workflows/pr-apple-local.yml@refs/heads/main'
                and env.get('RUNNER_NAME') in ('mac-ci-arm64-02', 'mac-ci-arm64-03-Gin')
                and env.get('MERGE') == env.get('GITHUB_SHA')
                and target in ('ios-arm64', 'ios-simulator-arm64', 'macos-arm64'))
    if not (unqualified_check(env) or reviewed):
        raise ValueError('native verification requires an unqualified PR or main build')
    run_id, attempt, revision = (env.get('GITHUB_RUN_ID', ''), env.get('GITHUB_RUN_ATTEMPT', ''),
                                 env.get('GITHUB_SHA', ''))
    if (not re.fullmatch(r'[1-9][0-9]*', run_id) or not re.fullmatch(r'[1-9][0-9]*', attempt)
            or not re.fullmatch(r'[0-9a-f]{40}', revision) or target not in TARGETS):
        raise ValueError('missing CI verification identity')
    actual = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=repo, text=True).strip()
    if actual != revision:
        raise ValueError('CI verification checkout does not match the workflow revision')
    directory = repo / 'out' / ('ci-native-build-' + target)
    output = repo / 'out' / ('ci-native-install-' + target)
    budget = {key: env[key] for key in ('AXIOM_PR_PAIR_JOBS', 'AXIOM_PR_SDK_PREPARED') if key in env}
    if budget and (env.get('GITHUB_EVENT_NAME') != 'pull_request'
                   or env.get('AXIOM_PR_APPLE_BUILD') != '1' or 'AXIOM_PR_IOS_JOBS' in env
                   or 'AXIOM_NATIVE_PARALLEL' in env
                   or budget not in ({'AXIOM_PR_PAIR_JOBS': '4'}, {'AXIOM_PR_SDK_PREPARED': '1'})):
        raise ValueError('Invalid hosted SDK pair budget')
    apple = None
    if env.get('AXIOM_PR_APPLE_BUILD') == '1':
        from tools.ci import apple_build
        if (env.get('GITHUB_EVENT_NAME') != 'pull_request' and not (
                reviewed and env.get('BUNDLE_IDENTITY'))) or target not in apple_build.SDK:
            raise ValueError('Apple reuse is restricted to hosted PR SDK checks')
        with apple_build.graph(target, directory) as (info, store):
            _compile_install(target, directory, output, offline=bool(budget))
            apple = apple_build.evidence(target, directory, output, info, store)
    else:
        _compile_install(target, directory, output, env.get('ANDROID_NDK_HOME'))
    if (output / 'native-manifest.json').exists():
        raise ValueError('CI verification must not produce publishable provenance')
    evidence = {'format': 'axiom-ci-native-verification-v1', 'target': target,
                'source_revision': revision, 'run_id': run_id, 'run_attempt': attempt,
                'qualification': 'NOT_QUALIFIED',
                'files': {p.relative_to(output).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                          for p in output.rglob('*') if p.is_file()}}
    if apple:
        evidence['apple'] = apple
        evidence['tree'] = subprocess.check_output(['git', 'rev-parse', 'HEAD^{tree}'], cwd=repo, text=True).strip()
    path = repo / 'out' / ('ci-native-evidence-' + target + '.json')
    path.write_text(json.dumps(evidence, indent=2) + '\n')
    return evidence


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('usage: verify_native_sdk.py TARGET')
    print(json.dumps(verify(sys.argv[1], os.environ)))
