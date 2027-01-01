"""Verify generic merged version PR evidence for a tag release.

The legacy version-specific verifier remains available for historical releases.
This path accepts an authorized maintainer and a successful PR gate attempt,
while binding the tested merge and source tree to the exact tagged commit.
"""
import re

from tools.release import pagination, version_pr



def identity(pr):
    """Bind the PR to this repository and main; title and branch name are descriptive."""
    try:
        version_pr.require(pr['base']['ref'] == 'main' and pr['draft'] is False
                           and pr['base']['repo']['id'] == pr['head']['repo']['id'] == version_pr.RID
                           and isinstance(pr['head']['ref'], str) and bool(pr['head']['ref']))
    except (KeyError, TypeError) as error:
        raise ValueError('Invalid version PR identity') from error


def maintainer(api, user):
    if (not isinstance(user, dict) or user.get('type') != 'User'
            or type(user.get('id')) is not int or user['id'] < 1
            or not isinstance(user.get('login'), str)
            or not re.fullmatch(r'[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?', user['login'])):
        raise ValueError('Invalid maintainer identity')
    permission = api('collaborators/' + user['login'] + '/permission')
    account = permission['user']
    if (permission['permission'] not in ('admin', 'maintain') or account['type'] != 'User'
            or account['id'] != user['id'] or account['login'] != user['login']):
        raise ValueError('Maintainer is not authorized')
    return True



def run_actors(api, event, run):
    """Authenticate the original actor and the maintainer initiating this attempt."""
    actor, trigger = run['actor'], run['triggering_actor']
    if (actor['login'] != event['actor'] or actor['id'] != event['actor_id']
            or trigger['login'] != event['triggering_actor']
            or type(trigger['id']) is not int or trigger['id'] < 1):
        raise ValueError('Release actors do not match the workflow run')
    maintainer(api, {'login':actor['login'], 'id':actor['id'], 'type':'User'})
    if trigger['login'] != actor['login'] or trigger['id'] != actor['id']:
        maintainer(api, {'login':trigger['login'], 'id':trigger['id'], 'type':'User'})
    return True


def latest_verification(history, number, base):
    """Select the latest verification of this PR/base, excluding metadata runs."""
    try:
        runs = history['workflow_runs']
        version_pr.require(isinstance(runs, list) and runs
                           and type(history['total_count']) is int
                           and history['total_count'] == len(runs)
                           and type(number) is int and number > 0
                           and isinstance(base, str) and re.fullmatch('[0-9a-f]{40}', base))
        for run in runs:
            version_pr.require(isinstance(run, dict) and isinstance(run['display_title'], str)
                               and type(run['run_number']) is int and run['run_number'] > 0)
        version_pr.require(len({run['run_number'] for run in runs}) == len(runs))
        prefix = f'verify #{number} main {base} '
        candidates = [run for run in runs if run['display_title'].startswith(prefix)]
        version_pr.require(bool(candidates))
        return max(candidates, key=lambda run: run['run_number'])
    except (KeyError, TypeError, ValueError) as error:
        raise ValueError('Incomplete version PR verification history') from error


def merged(sha, version, api, *, static=False):
    """Resolve the exact pre-merge test, then independently validate its tree and job evidence."""
    version_pr.require(re.fullmatch('[0-9a-f]{40}', sha))
    pull, = pagination.collect(api, 'commits/'+sha+'/pulls?per_page=100')
    version_pr.require(type(pull['number']) is int and pull['number'] > 0)
    pr = api('pulls/'+str(pull['number']))
    head, base = pr['head']['sha'], pr['base']['sha']
    version_pr.require(all(re.fullmatch('[0-9a-f]{40}', value) for value in (head, base)))
    history = pagination.collect(api, 'actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha='
                                 + head + '&per_page=100', 'workflow_runs')
    gate = latest_verification({'workflow_runs':history, 'total_count':len(history)}, pr['number'], base)
    parts = gate['display_title'].split()
    version_pr.require(len(parts) == 7)
    return evidence(sha, parts[4], gate['id'], version, api=api, static=static)


def evidence(sha, tested, checks, version, *, api=None, static=False):
    if api is None:
        api = version_pr.api
    try:
        version_pr.require(isinstance(sha, str) and re.fullmatch('[0-9a-f]{40}', sha)
                           and isinstance(tested, str) and re.fullmatch('[0-9a-f]{40}', tested)
                           and isinstance(version, str) and re.fullmatch(r'(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}', version)
                           and type(checks) is int and checks > 0)
        commit = api('git/commits/' + sha)
        base, head = [item['sha'] for item in commit['parents']]
        tested_commit = api('git/commits/' + tested)
        version_pr.require(commit['sha'] == sha and commit['verification']['verified'] is True
                           and tested_commit['sha'] == tested
                           and [item['sha'] for item in tested_commit['parents']] == [base, head]
                           and tested_commit['tree']['sha'] == commit['tree']['sha'])
        pulls = pagination.collect(api, 'commits/' + sha + '/pulls?per_page=100')
        version_pr.require(isinstance(pulls, list) and len(pulls) == 1)
        number = pulls[0]['number']
        version_pr.require(type(number) is int and number > 0)
        pr = api('pulls/' + str(number))
        version_pr.require(pr['number'] == number)
        identity(pr)
        version_pr.require(pr['merged'] is True and pr['merge_commit_sha'] == sha
                           and pr['base']['sha'] == base and pr['head']['sha'] == head)
        maintainer(api, pr['merged_by'])
        reviews = pagination.collect(api, 'pulls/' + str(pr['number']) + '/reviews?per_page=100')
        version_pr.independent(pr, head, reviews)  # Unresolved changes veto.
        history_path = 'actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=' + head + '&per_page=100'
        all_runs = pagination.collect(api, history_path, 'workflow_runs')
        history = {'workflow_runs': all_runs, 'total_count': len(all_runs)}
        run = latest_verification(history, number, base)
        attempt = run['run_attempt']
        parts = run['display_title'].split()
        version_pr.require(len(parts) == 7 and parts[:5] == ['verify', '#' + str(number), 'main', base, tested]
                           and parts[5].isdigit() and int(parts[5]) > 0 and parts[6] == 'linux')
        version_pr.require(type(attempt) is int and attempt > 0 and run['id'] == checks
                           and run['head_sha'] == head and run['event'] == 'pull_request'
                           and run['path'] == '.github/workflows/pr-gate.yml'
                           and run['repository']['id'] == run['head_repository']['id'] == version_pr.RID
                           and run['status'] == 'completed' and run['conclusion'] == 'success'
                           and run['display_title'].startswith(f"verify #{pr['number']} main {base} {tested} ")
                           and version_pr.utc(run['updated_at']) < version_pr.utc(pr['merged_at']))
        jobs = pagination.collect(api, f'actions/runs/{checks}/attempts/{attempt}/jobs?per_page=100', 'jobs')
        steps_required = version_pr.verification_steps(jobs)
        if static:
            version_pr.require({name for name, _ in steps_required} == {'classify', 'identity', 'pr-gate'}
                               and parts[5] == str(pr['changed_files']))
        for name, step_name in steps_required:
            matches = [job for job in jobs if job['name'] == name]
            version_pr.require(len(matches) == 1)
            job = matches[0]
            if static:
                version_pr.require(job['runner_group_name'] == 'GitHub Actions' and 'ubuntu-24.04' in job['labels'])
            steps = [step for step in job['steps'] if step['name'] == step_name]
            version_pr.require(job['run_id'] == checks and job['run_attempt'] == attempt
                               and job['head_sha'] == head and job['status'] == 'completed'
                               and job['conclusion'] == 'success' and type(job['runner_id']) is int
                               and job['runner_id'] > 0 and len(steps) == 1
                               and steps[0]['status'] == 'completed' and steps[0]['conclusion'] == 'success')
        return base, pr
    except (KeyError, TypeError, IndexError, ValueError) as error:
        raise ValueError('Invalid generic version PR evidence') from error
