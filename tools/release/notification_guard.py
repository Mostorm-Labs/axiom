"""At-most-once release notification guarded by a durable batch claim.

The caller serializes publishers and reads the complete authenticated claim
history for this commit. A pending claim is never resent: a lost webhook reply
cannot establish whether WeCom accepted the first send.
"""
import hashlib
import json
import re

from tools.release import parallel_policy, wecom_release


def context(identity, manifest_digest):
    if (not parallel_policy.valid_identity(identity) or not isinstance(manifest_digest, str)
            or not re.fullmatch('[0-9a-f]{64}', manifest_digest)):
        raise ValueError('Invalid notification batch')
    payload = {name:identity[name] for name in ('run', 'attempt', 'sha', 'ref', 'build')}
    payload['manifest'] = manifest_digest
    digest = hashlib.sha256(json.dumps(payload, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return 'axiom-release-notification/' + digest


def state(history):
    """Validate an append-only sequence of claimed and reconciled sends."""
    if not isinstance(history, list):
        raise ValueError('Untrusted notification claim')
    expected = 'pending'
    for index, item in enumerate(history):
        if expected == 'pending':
            if item != 'pending': raise ValueError('Ambiguous notification claim')
            expected = 'outcome'
        elif item == 'failure':
            expected = 'pending'
        elif item == 'success' and index == len(history)-1:
            return 'sent'
        else:
            raise ValueError('Ambiguous notification claim')
    return 'unknown' if expected == 'outcome' else 'clear'


def send_once(*, identity, facts, manifest_digest, release_id, verify_published, claims, claim, send, complete, reject=None):
    if (not parallel_policy.ready('publish', identity, facts)
            or type(release_id) is not int or release_id < 1):
        raise ValueError('Unverified notification source')
    name = context(identity, manifest_digest)
    # A caller must independently verify GitHub and every selected registry.
    if verify_published(identity, release_id, manifest_digest) is not True:
        raise ValueError('Publication readback failed')
    history = claims(name)
    current = state(history)
    if current == 'sent':
        return 'already-sent'
    if current == 'unknown':
        return 'delivery-unknown'
    # Claim creation must be durable and globally serialized per release.
    claim(name)
    if claims(name) != history + ['pending']:
        raise ValueError('Notification claim not established')
    try:
        send()
    except wecom_release.WeComRejected:
        if reject is not None:
            reject(name)
            if claims(name) != history + ['pending', 'failure']:
                raise ValueError('Notification rejection was not recorded')
        raise
    complete(name)
    if claims(name) != history + ['pending', 'success']:
        raise ValueError('Notification completion not established')
    return 'sent'


def reconcile(*, identity, facts, manifest_digest, release_id, verify_published, claims, record, decision):
    """Record an authorized operator's observation without sending a webhook."""
    if (not parallel_policy.ready('publish', identity, facts) or type(release_id) is not int or release_id < 1
            or decision not in ('delivered', 'not-delivered')):
        raise ValueError('Unverified notification reconciliation')
    name = context(identity, manifest_digest)
    if verify_published(identity, release_id, manifest_digest) is not True:
        raise ValueError('Publication readback failed')
    history = claims(name)
    if state(history) != 'unknown':
        raise ValueError('No ambiguous notification to reconcile')
    outcome = 'success' if decision == 'delivered' else 'failure'
    record(name, outcome)
    if claims(name) != history + [outcome]:
        raise ValueError('Notification reconciliation was not recorded')
    return decision
