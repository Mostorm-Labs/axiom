"""Select Apple jobs for a fresh release run using GitHub's allocation evidence."""
import json
import os
import re
import subprocess
import sys


WORKFLOW = '.github/workflows/sdk-preview-release.yml'
APPLE_JOBS = {
    'react-native / Build native macos-arm64': 'macos-arm64',
    'react-native / Build native ios-arm64': 'ios-arm64',
    'react-native / Build native ios-simulator-arm64': 'ios-simulator-arm64',
    'react-native / Package native SDKs': 'package',
}
ALLOCATION_FAILURE = 'The job was not acquired by Runner of type hosted even after multiple attempts'


def select_jobs(api, run_id, revision, ref_name):
    if not re.fullmatch(r'[1-9][0-9]*', run_id):
        raise ValueError('apple_fallback_run must be a numeric Actions run ID')
    path = f'actions/runs/{run_id}'
    run = api(path)
    if (run['path'] != WORKFLOW or run['head_sha'] != revision or
            run['head_branch'] != ref_name or run['event'] not in {'push', 'workflow_dispatch'} or
            run['run_attempt'] != 1 or run['status'] != 'completed' or
            run['conclusion'] != 'failure'):
        raise ValueError('expected a completed, failed first attempt of this exact release ref and workflow')

    selected = []
    for job in api(f'{path}/attempts/1/jobs')['jobs']:
        if job['conclusion'] in {'success', 'skipped'}:
            continue
        key = APPLE_JOBS.get(job['name'])
        if (key is None or job['labels'] != ['macos-15'] or
                job['conclusion'] not in {'failure', 'cancelled'} or
                job['runner_id'] != 0 or job['runner_name'] or job['steps']):
            raise ValueError(f"prior run contains a failure other than Apple allocation: {job['name']}")
        check_run_id = job['check_run_url'].rsplit('/', 1)[-1]
        if not re.fullmatch(r'[1-9][0-9]*', check_run_id):
            raise ValueError(f"invalid check run for {job['name']}")
        annotations = api(f'check-runs/{check_run_id}/annotations')
        if not any(annotation['annotation_level'] == 'failure' and
                   annotation['message'] == ALLOCATION_FAILURE for annotation in annotations):
            raise ValueError(f"no GitHub allocation failure annotation for {job['name']}")
        selected.append(key)

    if not selected:
        raise ValueError('prior run has no verified Apple runner allocation failure')
    return selected


def main():
    env = os.environ
    ref = env['GITHUB_REF']
    if (env['GITHUB_REPOSITORY'] != 'Mostorm-Labs/axiom' or
            env['GITHUB_EVENT_NAME'] != 'workflow_dispatch' or env['PUBLISH_RELEASE'] != 'true' or
            env['REF_PROTECTED'] != 'true' or env['APPROVED_APPLE_REF'] != ref or
            not re.fullmatch(r'refs/tags/v[0-9]+\.[0-9]+\.[0-9]+', ref)):
        raise ValueError('Apple fallback requires a manual publishing dispatch of the approved protected release tag')

    def api(path):
        return json.loads(subprocess.check_output(
            ['gh', 'api', f"repos/{env['GITHUB_REPOSITORY']}/{path}?per_page=100"], text=True))

    prior_run = env['PRIOR_RUN_ID']
    jobs = select_jobs(api, prior_run, env['GITHUB_SHA'], env['GITHUB_REF_NAME'])
    print(f"Verified hosted allocation failures in run {prior_run}: {', '.join(jobs)}")
    with open(env['GITHUB_OUTPUT'], 'a', encoding='utf-8') as output:
        print(f'jobs={json.dumps(jobs)}', file=output)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
