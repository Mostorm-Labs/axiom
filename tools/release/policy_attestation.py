"""Verify an isolated policy service's short-lived, run-bound conclusion.

This verifier holds no administrative or signing credentials and performs no
network calls or writes outside a disposable local directory. The caller must
obtain its public key and its independent SHA-256 pin from reviewed, protected
configuration; neither may be supplied by a candidate or attestation response.
This is not yet connected to the production release path.
"""
import base64
import binascii
import hashlib
import json
import re
import subprocess
import tempfile
import time
from pathlib import Path

ISSUER = 'axiom-release-policy-v1'
POLICY = 'immutable-version-tags-no-bypass-v1'
REPOSITORY = 'Mostorm-Labs/axiom'
REPOSITORY_ID = 1306396623
FIELDS = {'issuer', 'policy', 'decision', 'repository', 'repository_id', 'ref', 'sha',
          'run_id', 'attempt', 'build', 'nonce', 'issued_at', 'expires_at'}


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError('Duplicate attestation field')
        result[key] = value
    return result


def decode(value, limit):
    if not isinstance(value, str) or len(value) > limit * 2:
        raise ValueError('Malformed policy attestation')
    try:
        data = base64.b64decode(value, validate=True)
    except (binascii.Error, ValueError):
        raise ValueError('Malformed policy attestation') from None
    if not data or len(data) > limit:
        raise ValueError('Malformed policy attestation')
    return data


def verify(envelope, *, event, nonce, public_key, key_sha256, now=None):
    """Accept only a verified, fresh allow for this exact first-attempt tag run.

    ``event`` is a trusted Actions event independently validated by the caller.
    ``nonce`` is a freshly generated 32-byte random challenge for this request.
    The service signs the exact payload bytes with its isolated ECDSA key, using
    SHA-256. A new challenge and attestation are required before publication.
    """
    try:
        if (not isinstance(public_key, bytes) or not 1 <= len(public_key) <= 8192
                or not isinstance(key_sha256, str) or not re.fullmatch('[0-9a-f]{64}', key_sha256)
                or hashlib.sha256(public_key).hexdigest() != key_sha256
                or not isinstance(nonce, str) or not re.fullmatch('[0-9a-f]{64}', nonce)):
            raise ValueError('Invalid policy verifier configuration')
        if (not isinstance(event, dict) or event['repository'] != REPOSITORY
                or type(event['repository_id']) is not int or event['repository_id'] != REPOSITORY_ID
                or event['event'] != 'push' or event['ref_protected'] is not True
                or event['deleted'] is not False or event['forced'] is not False
                or not isinstance(event['ref'], str)
                or not re.fullmatch(r'refs/tags/v(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}', event['ref'])
                or not isinstance(event['sha'], str) or not re.fullmatch('[0-9a-f]{40}', event['sha'])
                or type(event['run_id']) is not int or event['run_id'] < 1
                or type(event['attempt']) is not int or event['attempt'] != 1
                or type(event['run_number']) is not int or event['run_number'] < 1):
            raise ValueError('Untrusted policy request')
        if not isinstance(envelope, dict) or set(envelope) != {'payload', 'signature'}:
            raise ValueError('Malformed policy attestation')
        payload, signature = decode(envelope['payload'], 4096), decode(envelope['signature'], 512)
        with tempfile.TemporaryDirectory(prefix='axiom-policy-') as directory:
            root = Path(directory)
            (root / 'key.pem').write_bytes(public_key)
            (root / 'signature').write_bytes(signature)
            try:
                checked = subprocess.run(['/usr/bin/openssl', 'dgst', '-sha256', '-verify', str(root / 'key.pem'),
                                          '-signature', str(root / 'signature')], input=payload,
                                         env={}, stdin=None, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                         timeout=10)
            except (OSError, subprocess.SubprocessError):
                raise ValueError('Policy signature verification unavailable') from None
            if checked.returncode:
                raise ValueError('Invalid policy signature')
        claims = json.loads(payload.decode('utf-8'), object_pairs_hook=unique_object)
        if not isinstance(claims, dict) or set(claims) != FIELDS:
            raise ValueError('Malformed policy claims')
        expected = dict(issuer=ISSUER, policy=POLICY, decision='allow', repository=REPOSITORY,
                        repository_id=REPOSITORY_ID, ref=event['ref'], sha=event['sha'],
                        run_id=event['run_id'], attempt=event['attempt'], build=event['run_number'], nonce=nonce)
        if any(type(claims[k]) is not type(value) or claims[k] != value for k, value in expected.items()):
            raise ValueError('Policy claims do not match this run')
        now = int(time.time()) if now is None else now
        issued, expires = claims['issued_at'], claims['expires_at']
        if (type(now) is not int or type(issued) is not int or type(expires) is not int
                or issued > now + 30 or expires <= now or expires <= issued or expires - issued > 120):
            raise ValueError('Expired or invalid policy attestation')
        return True
    except (KeyError, TypeError, UnicodeError, json.JSONDecodeError) as error:
        raise ValueError('Malformed policy attestation') from error
