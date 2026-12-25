"""Bind complete Build 0 regression to one qualified SDK release attempt."""
import json
import os
import re


REQUIRED = set("admit conformance semantic route_mac route_win web windows apple native "
               "infrastructure release_contract windows_adapter android_adapter".split())


def check(jobs, env):
    if not isinstance(jobs, dict) or jobs.keys() != REQUIRED:
        return None
    expected = dict.fromkeys(REQUIRED, 'success')
    for route, covered in [('route_mac', ['web', 'apple']), ('route_win', ['windows'])]:
        target = jobs[route].get('outputs', {}).get('target')
        if target == 'local' and env.get('GITHUB_EVENT_NAME') == 'workflow_dispatch':
            expected.update(dict.fromkeys(covered, 'skipped'))
        elif target != 'hosted':
            return None
    if any(jobs[k].get('result') != v for k, v in expected.items()):
        return None
    run, attempt, sha, ref = (env.get('GITHUB_' + key, '') for key in ('RUN_ID', 'RUN_ATTEMPT', 'SHA', 'REF'))
    if (not re.fullmatch('[1-9][0-9]*', run) or attempt != '1' or sha != env.get('CONTROL_SHA')
            or not re.fullmatch('[0-9a-f]{40}', sha) or not re.fullmatch(r'refs/tags/v\d+\.\d+\.\d+', ref)):
        return None
    proof = ':'.join((run, attempt, sha, ref))
    if expected['apple'] == 'success':
        outputs = jobs['apple'].get('outputs')
        if not isinstance(outputs, dict) or outputs.get('evidence') != proof or any(
                outputs.get(role) != 'success' for role in ('device', 'simulator', 'adapter')):
            return None
    return proof


if __name__ == "__main__":
    proof = check(json.loads(os.environ['RESULTS']), os.environ)
    if not proof:
        raise SystemExit("Missing or failed SDK regression checks")
    with open(os.environ['GITHUB_OUTPUT'], 'a') as out:
        print('evidence=' + proof, file=out)
