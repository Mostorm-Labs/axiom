"""Derive same-run publication facts from authenticated GitHub job results.

This prospective verifier assumes the trusted control workflow enforces its
DAG and the manifest job uses an immutable unique artifact name. The caller
must separately authenticate source authorization, artifacts and the tag.
"""
from tools.release import parallel_policy, producer_evidence

EXTRA = {
    'shadow-admission / admission': ('Verify read-only tag admission',),
    'sdk / regression-proof': ('Bind regression to this SDK candidate',),
    'sdk / release-conformance / hosted': ('Run RELEASE conformance',),
    'sdk / protocol-candidate': ('Build fixtures and test the packed protocol in a clean consumer',
                                 'Bind the Protocol packet to this verified job',
                                 'Check removal on this hosted producer even on cancellation'),
    'sdk / Check release delivery': ('Require the actual SDK regression, platform evidence and sealed producer receipts',),
    'sdk / verify-release': ('Verify release identity, SDK and demo pairs, shared fonts and native receipts',
                             'Record verified batch manifest', 'Retain immutable verified batch manifest',
                             'Check removal on this hosted producer even on cancellation'),
    'sdk / cleanup-delivery': ('Require receipts from the original hosts',),
}


def validate(*, identity, run, jobs, total_count):
    try:
        if not parallel_policy.valid_identity(identity):
            raise ValueError('Invalid release identity')
        if (run['id'] != identity['run'] or run['run_attempt'] != identity['attempt']
                or run['run_number'] != identity['build'] or run['head_sha'] != identity['sha']
                or run['head_branch'] != identity['ref'].removeprefix('refs/tags/')
                or run['event'] != identity['event'] or run['path'] != '.github/workflows/sdk-preview-release.yml'
                or run['status'] not in ('in_progress', 'completed')
                or run['repository']['id'] != 1306396623 or run['head_repository']['id'] != 1306396623
                or run['actor']['id'] != identity['actor_id'] or run['triggering_actor']['id'] != identity['actor_id']
                or run['actor']['login'] != identity['actor'] or run['triggering_actor']['login'] != identity['actor']):
            raise ValueError('Untrusted original run')
        producer_evidence.validate(run_id=identity['run'], revision=identity['sha'], attempt=identity['attempt'],
                                   total_count=total_count, jobs=jobs)
        for name, required in EXTRA.items():
            matching = [job for job in jobs if job['name'] == name]
            if len(matching) != 1:
                raise ValueError('Missing or ambiguous release job')
            job = matching[0]
            if (job['run_id'] != identity['run'] or job['run_attempt'] != identity['attempt']
                    or job['head_sha'] != identity['sha'] or job['status'] != 'completed'
                    or job['conclusion'] != 'success' or type(job['runner_id']) is not int or job['runner_id'] < 1):
                raise ValueError('Untrusted release job')
            numbers = []
            for label in required:
                matches = [step for step in job['steps'] if step['name'] == label]
                if (len(matches) != 1 or matches[0]['status'] != 'completed'
                        or matches[0]['conclusion'] != 'success' or type(matches[0]['number']) is not int):
                    raise ValueError('Missing or unsuccessful release step')
                numbers.append(matches[0]['number'])
            if numbers != sorted(set(numbers)) or any(number < 1 for number in numbers):
                raise ValueError('Release steps are out of order')
        # These facts summarize only the authenticated workflow job results. The
        # caller must still check package bytes, signatures and live tag state.
        names = parallel_policy.PUBLICATION | {'admission'}
        return {name: dict(result='success', run=identity['run'], attempt=identity['attempt'],
                           sha=identity['sha'], ref=identity['ref'], build=identity['build']) for name in names}
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Malformed release job evidence') from error
