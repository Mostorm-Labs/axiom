"""Bind the exact common checks or the complete standalone regression to this attempt."""
import json
import os
import re


REQUIRED = set("admit conformance semantic route_mac web windows apple native "
               "infrastructure release_contract windows_adapter android_adapter".split())


def check(jobs, env):
    if not isinstance(jobs, dict) or jobs.keys() != REQUIRED:
        return None
    expected = dict.fromkeys(REQUIRED, 'success')
    staged = env.get('STAGED') == 'true'
    if staged:
        if (env.get('GITHUB_EVENT_NAME') != 'push'
                and not (env.get('SHADOW') == 'true' and env.get('GITHUB_EVENT_NAME') == 'workflow_dispatch')):
            return None
        expected.update(dict.fromkeys(('web', 'windows', 'apple', 'native'), 'skipped'))
    target = jobs['route_mac'].get('outputs', {}).get('target')
    local = target == 'local' and not staged and env.get('GITHUB_EVENT_NAME') == 'workflow_dispatch'
    if local:
        expected.update(web='skipped', apple='skipped')
    elif target != 'hosted':
        return None
    if any(jobs[k].get('result') != v for k, v in expected.items()):
        return None
    run, attempt, sha, ref = (env.get('GITHUB_' + key, '') for key in ('RUN_ID', 'RUN_ATTEMPT', 'SHA', 'REF'))
    if (not re.fullmatch('[1-9][0-9]*', run) or not re.fullmatch('[1-9][0-9]*', attempt)
            or (env.get('SHADOW') != 'true' and attempt != '1')
            or not re.fullmatch('[0-9a-f]{40}', sha) or not re.fullmatch(r'refs/tags/v\d+\.\d+\.\d+(?:-rc\.[1-9][0-9]*)?', ref)):
        return None
    if env.get('SHADOW') == 'true':
        try:
            build = env['GITHUB_RUN_NUMBER']
            source = json.loads(env['SOURCE_PROOF'])
            if (not staged or not re.fullmatch('[1-9][0-9]*', build)
                    or not isinstance(source, dict)
                    or any(type(source.get(key)) is not int for key in ('run', 'attempt', 'build'))
                    or source != dict(run=int(run), attempt=int(attempt), sha=sha, ref=ref, build=int(build))):
                return None
        except (KeyError, TypeError, ValueError):
            return None
    elif sha != env.get('CONTROL_SHA'):
        return None
    proof = ':'.join((run, attempt, sha, ref))
    if staged:
        return 'common:' + proof
    if local:
        return proof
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
