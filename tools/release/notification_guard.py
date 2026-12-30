"""At-most-once release notification guarded by a durable batch claim.

The caller serializes publishers and reads the complete authenticated claim
history for this commit. A pending claim is never resent: a lost webhook reply
cannot establish whether WeCom accepted the first send.
"""
import hashlib
import json
import re

from tools.release import parallel_policy


def context(identity, manifest_digest):
    if (not parallel_policy.valid_identity(identity) or not isinstance(manifest_digest, str)
            or not re.fullmatch('[0-9a-f]{64}', manifest_digest)):
        raise ValueError('Invalid notification batch')
    payload = {name:identity[name] for name in ('run', 'attempt', 'sha', 'ref', 'build')}
    payload['manifest'] = manifest_digest
    digest = hashlib.sha256(json.dumps(payload, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return 'axiom-release-notification/' + digest


def send_once(*, identity, facts, manifest_digest, release_id, verify_published, claims, claim, send, complete):
    if (not parallel_policy.ready('publish', identity, facts)
            or type(release_id) is not int or release_id < 1):
        raise ValueError('Unverified notification source')
    name = context(identity, manifest_digest)
    # A caller must independently verify GitHub and every selected registry.
    if verify_published(identity, release_id, manifest_digest) is not True:
        raise ValueError('Publication readback failed')
    history = claims(name)
    if not isinstance(history, list) or any(item not in ('pending', 'success') for item in history):
        raise ValueError('Untrusted notification claim')
    if history == ['pending', 'success']:
        return 'already-sent'
    if history == ['pending']:
        return 'delivery-unknown'
    if history:
        raise ValueError('Ambiguous notification claim')
    # Claim creation must be durable and globally serialized per release.
    claim(name)
    if claims(name) != ['pending']:
        raise ValueError('Notification claim not established')
    send()
    complete(name)
    if claims(name) != ['pending', 'success']:
        raise ValueError('Notification completion not established')
    return 'sent'
