"""Verify archives once and authenticate the hosted job's receipt before promotion."""
import hashlib
import json
import os
import re
import subprocess
import time

from tools.release import candidate_run, pagination, recovery_state
from tools.release.candidate_run import require

WORKFLOW = 'sdk-candidate-verify.yml'
JOB = 'Verify original SDK packets'
STEPS = ['Checkout reviewed verification control', 'Verify every original candidate archive']
PREFIX = 'Verified SDK candidate archives SHA256 '


def receipt(api, download, name, sha, control, run_id, *, verify_packet=None, notes=None):
    # Both sides derive identical expected file hashes (including separate npm and
    # Protocol producer receipts). Only the hosted side downloads the large ZIPs.
    contexts = {}

    def packet(item, expected=None):
        if verify_packet is not None:
            verify_packet(item, expected)
        contexts[item['name']] = expected

    value, files, packets = candidate_run.inspect(api, download, name, sha, verify_packet=packet, notes=notes)
    require(len(contexts) == len(packets) > 0)
    data = dict(control=control, verification_run=run_id, attempt=1, binding=value.annotation(),
                files=files, packets=packets, contexts=contexts)
    digest = hashlib.sha256(json.dumps(data, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return value, PREFIX + digest


def current(api, control):
    branch = api('branches/main')
    require(branch['protected'] is True and branch['commit']['sha'] == control)


def hosted():
    from tools.release import promote
    e = os.environ
    control = e['GITHUB_SHA']
    require(e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['GITHUB_RUN_ATTEMPT'] == '1'
            and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch' and e['GITHUB_REF_PROTECTED'] == 'true'
            and e['GITHUB_WORKFLOW_REF'] == promote.REPO+'/.github/workflows/'+WORKFLOW+'@refs/heads/main'
            and e['GITHUB_WORKFLOW_SHA'] == control and e['GITHUB_REF'] == 'refs/heads/main'
            and e['GITHUB_ACTOR'] == e['GITHUB_TRIGGERING_ACTOR']
            and re.fullmatch('[0-9a-f]{40}', e['REVISION']))
    require(subprocess.check_output(['git','--no-replace-objects','rev-parse','HEAD'], text=True).strip() == control)
    current(promote.api, control)
    actor = promote.api('collaborators/'+e['GITHUB_ACTOR']+'/permission')
    require(actor['permission'] == 'admin' and actor['user']['id'] == int(e['GITHUB_ACTOR_ID']))
    _, message = receipt(promote.api, promote.download, e['CANDIDATE'], e['REVISION'], control,
                         int(e['GITHUB_RUN_ID']), verify_packet=promote.verify_packet)
    print('::notice::'+message)


def dispatch(repo, name, sha, control):
    # Same single-request run ID receipt as main-route.cjs. Never guess the latest run.
    body = dict(ref='main', inputs=dict(candidate=name, revision=sha, control=control))
    result = subprocess.check_output([
        'gh','api','--method','POST','-H','X-GitHub-Api-Version: 2026-03-10',
        f'repos/{repo}/actions/workflows/{WORKFLOW}/dispatches','--input','-'],
        input=json.dumps(body), text=True)
    return json.loads(result)['workflow_run_id']


def verify(api, download, user, name, sha, control, run_id, *, sleep=time.sleep, live=False, notes=None):
    require(type(run_id) is int and run_id > 0)
    print(f'Checking https://github.com/Mostorm-Labs/axiom/actions/runs/{run_id}', flush=True)
    path = 'actions/runs/'+str(run_id)
    for _ in range(120):
        run = api(path)
        require(run['id'] == run_id and run['path'] == '.github/workflows/'+WORKFLOW
                and run['repository']['id'] == run['head_repository']['id'] == 1306396623
                and run['event'] == ('workflow_run' if live else 'workflow_dispatch') and run['run_attempt'] == 1
                and run['head_branch'] == 'main' and run['head_sha'] == control
                and all((run[k]['login'],run[k]['id']) == (user['login'],user['id'])
                        for k in ('actor','triggering_actor')))
        if live or run['status'] == 'completed':
            break
        sleep(10)
    # For the automatic route the writer is still running in this same workflow.
    # Only the isolated verification job must already be complete.
    require((run['status'], run['conclusion']) ==
            (('in_progress', None) if live else ('completed', 'success')))
    jobs = recovery_state.items(api, path+'/attempts/1/jobs', 'jobs')
    if not live:
        require(all(j['name'] == JOB or j['conclusion'] == 'skipped' for j in jobs))
    job = candidate_run.job_success(jobs, JOB, STEPS, run)
    annotations = pagination.collect(api, f"check-runs/{job['id']}/annotations?per_page=100", annotation=True)
    value, expected = receipt(api, download, name, sha, control, run_id, notes=notes)
    matches = [n for n in annotations if n['message'].startswith(PREFIX)]
    require(len(matches) == 1 and matches[0]['annotation_level'] == 'notice' and matches[0]['message'] == expected)
    current(api, control)
    return value


if __name__ == '__main__':
    hosted()
