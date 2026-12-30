"""Bind the retained Protocol candidate to one exact first-attempt job."""
import json
import os
import re
import subprocess
import sys
import time

REPOSITORY = 'Mostorm-Labs/axiom'
NAMES = ('protocol-candidate', 'sdk / protocol-candidate')


def validate(run_id, revision):
    if not re.fullmatch('[1-9][0-9]*', run_id) or not re.fullmatch('[0-9a-f]{40}', revision):
        raise ValueError('invalid source run or revision')


def candidate(jobs, run_id, revision, attempt=1):
    validate(run_id, revision)
    if type(attempt) is not int or attempt < 1:
        raise ValueError('invalid source attempt')
    # Count both spellings before checking the result. A failed duplicate also blocks.
    matches = [job for job in jobs if job.get('name') in NAMES]
    if len(matches) != 1:
        raise ValueError('Expected one protocol candidate')
    job, = matches
    if (job.get('run_id') != int(run_id) or type(job.get('run_attempt')) is not int or job['run_attempt'] != attempt
            or job.get('head_sha') != revision or job.get('status') != 'completed'
            or job.get('conclusion') != 'success' or any(type(job.get(k)) is not int or job[k] <= 0
                                                        for k in ('id', 'runner_id'))):
        raise ValueError('Unverified protocol candidate')
    return job['id']


def verify(run, jobs, run_id, revision, attempt=1):
    validate(run_id, revision)
    if (run.get('id') != int(run_id) or run.get('path') != '.github/workflows/sdk-preview-release.yml'
            or run.get('head_sha') != revision or run.get('status') != 'completed' or run.get('run_attempt') != attempt
            or run.get('event') not in ('push', 'workflow_dispatch')
            or run.get('head_repository', {}).get('full_name') != REPOSITORY):
        raise ValueError('source run identity is not eligible')
    return candidate(jobs, run_id, revision, attempt)


def gh(path):
    return json.loads(subprocess.check_output(['gh', 'api', path], text=True))


def retained_jobs(path, run_id, revision, current, attempt=1):
    # A live attempt may still be indexing its completed producer.
    seen = None
    for poll in range(6):
        jobs, total = [], None
        for number in range(1, 101):
            page = gh(path + '/jobs?per_page=100' + ('' if number == 1 else '&page=' + str(number)))
            items, count = page['jobs'], page['total_count']
            if (not isinstance(items, list) or len(items) > 100 or type(count) is not int or count < 0
                    or (total is not None and total != count)):
                raise ValueError('Ambiguous protocol job listing')
            total = count
            jobs.extend(items)
            if len(jobs) > total:
                raise ValueError('Ambiguous protocol job listing')
            if len(items) < 100:
                break
        else:
            raise ValueError('Protocol job listing exceeds safety limit')
        if len(jobs) >= 100:
            ids = [job['id'] for job in jobs]
            if any(type(identifier) is not int or identifier < 1 for identifier in ids) or len(set(ids)) != len(ids):
                raise ValueError('Ambiguous protocol job listing')
        matches = [j for j in jobs if j.get('name') in NAMES]
        if len(matches) > 1:
            raise ValueError('Ambiguous protocol job listing')
        if matches:
            job_id = candidate(jobs, run_id, revision, attempt)
            if seen is not None and seen != job_id:
                raise ValueError('Protocol producer changed')
            seen = job_id
            if len(jobs) == total:
                return jobs
        if not current or poll == 5:
            break
        active = gh(path)
        if (active.get('id') != int(run_id) or active.get('run_attempt') != attempt or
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
    attempt_text = os.environ.get('GITHUB_RUN_ATTEMPT', '1') if current and os.environ.get('AXIOM_AUTO_PROTOCOL') == 'true' else '1'
    if not re.fullmatch('[1-9][0-9]*', attempt_text):
        raise ValueError('invalid source attempt')
    attempt = int(attempt_text)
    path = f'repos/{REPOSITORY}/actions/runs/{run_id}/attempts/{attempt}'
    if not current:
        run = gh(path)
    jobs = retained_jobs(path, run_id, revision, current, attempt)
    if current:
        print(candidate(jobs, run_id, revision, attempt))
    else:
        verify(run, jobs, run_id, revision, attempt)
        print(run['run_number'])


if __name__ == '__main__':
    main()
