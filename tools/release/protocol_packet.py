"""Obtain a Protocol packet reference only from the authenticated producer job."""
import re

from tools.release import pagination, parallel_policy, recovery_state


def collect(identity, facts, *, api):
    if not parallel_policy.ready('publish', identity, facts):
        raise ValueError('Unverified release batch')
    jobs = recovery_state.items(api, f"actions/runs/{identity['run']}/attempts/{identity['attempt']}/jobs", 'jobs')
    matching = [job for job in jobs if job.get('name') == 'sdk / protocol-candidate']
    if len(matching) != 1:
        raise ValueError('Missing or ambiguous Protocol producer')
    job = matching[0]
    if (type(job.get('id')) is not int or job['id'] < 1 or job.get('run_id') != identity['run']
            or type(job.get('run_attempt')) is not int or job['run_attempt'] != identity['attempt']
            or job.get('head_sha') != identity['sha'] or job.get('status') != 'completed'
            or job.get('conclusion') != 'success'):
        raise ValueError('Untrusted Protocol producer')
    return receipt(api, job)


def receipt(api, job):
    annotations = pagination.collect(api, f"check-runs/{job['id']}/annotations?per_page=100", annotation=True)
    messages = [item.get('message') for item in annotations if isinstance(item, dict)]
    prefix_hash, prefix_packet = 'Verified protocol SHA256 ', 'Verified protocol packet '
    digests = [message.removeprefix(prefix_hash) for message in messages
               if isinstance(message, str) and message.startswith(prefix_hash)]
    packets = [message.removeprefix(prefix_packet) for message in messages
               if isinstance(message, str) and message.startswith(prefix_packet)]
    if (len(digests) != 1 or not re.fullmatch('[0-9a-f]{64}', digests[0])
            or len(packets) != 1 or not re.fullmatch('[1-9][0-9]*:[0-9a-f]{64}', packets[0])):
        raise ValueError('Missing or ambiguous Protocol packet proof')
    return {'candidate.tgz':digests[0]}, packets[0]
