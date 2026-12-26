"""Bind the retained Protocol candidate to one exact first-attempt job."""
import json
import re
import subprocess
import sys
import time

REPOSITORY = 'Mostorm-Labs/axiom'
NAMES = ('protocol-candidate', 'sdk / protocol-candidate')


def validate(run_id, revision):
    if not re.fullmatch('[1-9][0-9]*', run_id) or not re.fullmatch('[0-9a-f]{40}', revision):
        raise ValueError('invalid source run or revision')


def candidate(jobs, run_id, revision):
    validate(run_id, revision)
    # Count both spellings before checking the result. A failed duplicate also blocks.
    matches = [job for job in jobs if job.get('name') in NAMES]
    if len(matches) != 1:
        raise ValueError('Expected one protocol candidate')
    job, = matches
    if (job.get('run_id') != int(run_id) or type(job.get('run_attempt')) is not int or job['run_attempt'] != 1
            or job.get('head_sha') != revision or job.get('status') != 'completed'
            or job.get('conclusion') != 'success' or any(type(job.get(k)) is not int or job[k] <= 0
                                                        for k in ('id', 'runner_id'))):
        raise ValueError('Unverified protocol candidate')
    return job['id']


def verify(run, jobs, run_id, revision):
    validate(run_id, revision)
    if (run.get('id') != int(run_id) or run.get('path') != '.github/workflows/sdk-preview-release.yml'
            or run.get('head_sha') != revision or run.get('status') != 'completed' or run.get('run_attempt') != 1
            or run.get('event') not in ('push', 'workflow_dispatch')
            or run.get('head_repository', {}).get('full_name') != REPOSITORY):
        raise ValueError('source run identity is not eligible')
    return candidate(jobs, run_id, revision)


def gh(path):
    return json.loads(subprocess.check_output(['gh', 'api', path], text=True))


def retained_jobs(path, run_id, revision, current):
    # Only a live first attempt may still be indexing its completed producer.
    seen = None
    for poll in range(6):
        page = gh(path + '/jobs?per_page=100')
        jobs = page['jobs']
        matches = [j for j in jobs if j.get('name') in NAMES]
        if not len(jobs) <= page['total_count'] <= 100 or len(matches) > 1:
            raise ValueError('Ambiguous protocol job listing')
        if matches:
            job_id = candidate(jobs, run_id, revision)
            if seen is not None and seen != job_id:
                raise ValueError('Protocol producer changed')
            seen = job_id
            if len(jobs) == page['total_count']:
                return jobs
        if not current or poll == 5:
            break
        active = gh(path)
        if (active.get('id') != int(run_id) or active.get('run_attempt') != 1 or
                active.get('path') != '.github/workflows/sdk-preview-release.yml' or
                active.get('head_repository', {}).get('full_name') != REPOSITORY or
                active.get('head_sha') != revision or active.get('status') not in ('queued', 'in_progress')):
            break
        time.sleep(3)
    raise ValueError('Incomplete protocol job listing')


def main():
    current = sys.argv[1] == '--job'
    run_id, revision = sys.argv[2:] if current else sys.argv[1:]
    validate(run_id, revision)
    path = f'repos/{REPOSITORY}/actions/runs/{run_id}/attempts/1'
    if not current:
        run = gh(path)
    jobs = retained_jobs(path, run_id, revision, current)
    if current:
        print(candidate(jobs, run_id, revision))
    else:
        verify(run, jobs, run_id, revision)
        print(run['run_number'])


if __name__ == '__main__':
    main()
