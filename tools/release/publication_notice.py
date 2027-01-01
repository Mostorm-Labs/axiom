"""Revalidate a completed release before an at-most-once WeCom notification."""
import hashlib
import json
import os
from pathlib import Path
import re

from tools.release import candidate_refs
from tools.release import (batch_manifest, notification_guard, notification_status, package_inventory,
                           parallel_policy, recovery_state, upload_resume, wecom_release)

JOB = 'sdk / Publish verified GitHub release'
STEP = 'Publish and read back the exact registry and GitHub batch'


def verify(*, identity, facts, files, release_id, manifest_digest, api, artifact_bytes, asset_bytes, publisher=None):
    if not parallel_policy.ready('publish', identity, facts) or type(release_id) is not int or release_id < 1:
        raise ValueError('Unverified release notice')
    expected = package_inventory.EXPECTED | {'SHA256SUMS', 'release.json'}
    if (not isinstance(files, dict) or not expected <= set(files)
            or set(files) - expected - {'axiom-mcp.tgz'}):
        raise ValueError('Invalid notification delivery scope')
    digests = {name:files[name] for name in expected}
    manifest = batch_manifest.contents(identity, digests, expected)
    if hashlib.sha256(manifest).hexdigest() != manifest_digest:
        raise ValueError('Notification manifest differs')
    source = publisher or dict(run=identity['run'], attempt=identity['attempt'], sha=identity['sha'], job=JOB, step=STEP)
    if (not isinstance(source, dict) or set(source) != {'run','attempt','sha','job','step'}
            or type(source['run']) is not int or source['run'] < 1
            or type(source['attempt']) is not int or source['attempt'] < 1
            or not isinstance(source['sha'], str) or not re.fullmatch('[0-9a-f]{40}', source['sha'])
            or (source['job'], source['step']) not in ((JOB, STEP),
                ('Resume same-batch publication', 'Resume and read back the exact original batch'))):
        raise ValueError('Invalid publication job identity')
    jobs = recovery_state.items(api, f"actions/runs/{source['run']}/attempts/{source['attempt']}/jobs", 'jobs')
    matches = [job for job in jobs if job.get('name') == source['job']]
    if len(matches) != 1:
        raise ValueError('Missing or ambiguous publisher')
    job = matches[0]
    steps = [step for step in job.get('steps', []) if step.get('name') == source['step']]
    if (job.get('run_id') != source['run'] or job.get('run_attempt') != source['attempt']
            or job.get('head_sha') != source['sha'] or job.get('status') != 'completed'
            or job.get('conclusion') != 'success' or type(job.get('runner_id')) is not int or job['runner_id'] < 1
            or len(steps) != 1 or steps[0].get('status') != 'completed' or steps[0].get('conclusion') != 'success'):
        raise ValueError('Publisher did not complete the exact batch')
    state = recovery_state.collect(identity=identity, facts=facts, digests=digests, expected=expected,
                                   api=api, artifact_bytes=artifact_bytes, asset_bytes=asset_bytes)
    if state['release']['id'] != release_id or state['release']['draft']:
        raise ValueError('Release was not published')
    missing = upload_resume.plan(identity=identity, facts=facts, digests=state['digests'],
                                 expected=set(state['digests']), release=state['release'],
                                 assets=state['assets'], tag_sha=state['tag_sha'])
    if missing:
        raise ValueError('Published release is incomplete')
    return True


def main(environ):
    from tools.release import github_read, recovery_admission, round_evidence, trusted_run
    job = environ.get('GITHUB_JOB')
    if job not in ('notify-auto', 'notify-recovery') or environ.get('AXIOM_AUTO_NOTIFY') != 'true':
        raise ValueError('Untrusted notification entry')
    token, key = environ['GH_TOKEN'], environ['WECOM_ROBOTS_KEY']
    if not key or not re.fullmatch('[A-Za-z0-9_-]+', key):
        raise ValueError('Missing notification identity')
    reader = github_read.GitHubRead(token)
    publisher = None
    if job == 'notify-auto':
        event = trusted_run.event_from_environment(environ)
        trusted_run.admit(event, 'notify', api=reader.api)
        identity, facts = round_evidence.collect(event, api=reader.api)
    else:
        import subprocess
        event = recovery_admission.event_from_environment(environ)
        identity, facts = recovery_admission.collect(event, api=reader.api, role='notify')
        revision = subprocess.check_output(['git', '--no-replace-objects', 'rev-parse', 'HEAD'], text=True).strip()
        if revision != identity['sha']:
            raise ValueError('Notification checkout differs from original source')
        publisher = dict(run=event['run_id'], attempt=event['attempt'], sha=event['control_sha'],
                         job='Resume same-batch publication', step='Resume and read back the exact original batch')
    payload = json.loads(environ['DELIVERY_FILES'])
    identity = batch_manifest.with_notes(identity, payload)
    files = payload['files']
    release_id = int(environ['RELEASE_ID'])
    digest = environ['MANIFEST_DIGEST']
    store = notification_status.NotificationStatus(token, identity['sha'], identity['run'])
    def published(candidate, item, manifest):
        return verify(identity=candidate, facts=facts, files=files, release_id=item, manifest_digest=manifest,
                      api=reader.api, artifact_bytes=reader.artifact, asset_bytes=reader.asset, publisher=publisher)
    content = message(identity, environ)
    outcome = notification_guard.send_once(identity=identity, facts=facts, manifest_digest=digest,
        release_id=release_id, verify_published=published, claims=store.claims,
        claim=lambda context:store.write(context, 'pending'), send=lambda:wecom_release.send_message(key, content),
        complete=lambda context:store.write(context, 'success'), reject=lambda context:store.write(context, 'failure'))
    if outcome == 'delivery-unknown':
        raise ValueError('Previous notification delivery is unknown')
    print('Release notification accepted or already recorded')


def message(identity, environ):
    # Finish all fallible formatting before the claim. Only historical releases
    # use the original Git/gh history lookup, without the webhook key.
    if 'changelist' in identity:
        return wecom_release.formal_message(identity, 'full')
    secret = os.environ.pop('WECOM_ROBOTS_KEY', None)
    try:
        message_env = dict(environ, CHANNEL='full')
        message_env.pop('WECOM_ROBOTS_KEY', None)
        message_env.update(GITHUB_SHA=identity['sha'], GITHUB_REF_NAME=candidate_refs.release_tag(identity),
                           GITHUB_RUN_ID=str(identity['run']), GITHUB_RUN_NUMBER=str(identity['build']))
        message = wecom_release.release_message(message_env)
    finally:
        if secret is not None:
            os.environ['WECOM_ROBOTS_KEY'] = secret
    if not message or len(message.encode('utf-8')) > wecom_release.MAX_MARKDOWN_BYTES:
        raise ValueError('Invalid notification content')
    return message


if __name__ == '__main__':
    import sys
    try:
        main(os.environ)
    except Exception:
        sys.exit('Notification stopped; inspect the durable notification claim')
