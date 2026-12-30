"""Synthetic policy signatures only; no service, network or production keys."""
import base64
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

from tools.release import policy_attestation as policy


class PolicyAttestation(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        root = Path(cls.temp.name)
        cls.private = root / 'test-key.pem'
        cls.public = root / 'test-public.pem'
        subprocess.run(['/usr/bin/openssl', 'ecparam', '-name', 'prime256v1', '-genkey', '-noout',
                        '-out', str(cls.private)], check=True, capture_output=True)
        subprocess.run(['/usr/bin/openssl', 'pkey', '-in', str(cls.private), '-pubout',
                        '-out', str(cls.public)], check=True, capture_output=True)
        cls.key = cls.public.read_bytes()
        cls.pin = hashlib.sha256(cls.key).hexdigest()

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        self.event = dict(repository=policy.REPOSITORY, repository_id=policy.REPOSITORY_ID,
                          event='push', ref_protected=True, deleted=False, forced=False,
                          ref='refs/tags/v3.1.0', sha='a'*40, run_id=42, attempt=1, run_number=17)
        self.nonce = 'b'*64
        self.claims = dict(issuer=policy.ISSUER, policy=policy.POLICY, decision='allow',
                           repository=policy.REPOSITORY, repository_id=policy.REPOSITORY_ID,
                           ref=self.event['ref'], sha=self.event['sha'], run_id=42, attempt=1,
                           build=17, nonce=self.nonce, issued_at=1000, expires_at=1090)

    def envelope(self, data=None):
        payload = data if data is not None else json.dumps(self.claims, separators=(',', ':')).encode()
        signature = subprocess.run(['/usr/bin/openssl', 'dgst', '-sha256', '-sign', str(self.private)],
                                   input=payload, check=True, capture_output=True).stdout
        return dict(payload=base64.b64encode(payload).decode(), signature=base64.b64encode(signature).decode())

    def verify(self, envelope=None, **change):
        args = dict(event=self.event, nonce=self.nonce, public_key=self.key, key_sha256=self.pin, now=1020)
        return policy.verify(self.envelope() if envelope is None else envelope, **(args | change))

    def test_valid_same_run_conclusion(self):
        self.assertTrue(self.verify())

    def test_rejects_each_wrong_claim_even_when_correctly_signed(self):
        for key, value in [('issuer', 'other'), ('policy', 'other'), ('decision', 'deny'),
                           ('repository', 'evil/repo'), ('repository_id', 1), ('ref', 'refs/tags/v3.1.1'),
                           ('sha', 'f'*40), ('run_id', 43), ('attempt', 2), ('build', 18),
                           ('nonce', 'c'*64), ('issued_at', 1051), ('expires_at', 1020)]:
            with self.subTest(key=key):
                original = self.claims[key]
                self.claims[key] = value
                with self.assertRaises(ValueError):
                    self.verify()
                self.claims[key] = original
        for now, issued, expires in ((1020,1000,1121), (1020,1020,1020), (1020,1051,1090)):
            self.claims.update(issued_at=issued, expires_at=expires)
            with self.assertRaises(ValueError):
                self.verify(now=now)

    def test_unsigned_changed_malformed_and_duplicate_claims_rejected(self):
        good = self.envelope()
        for env in ({}, {'payload': good['payload']}, good | {'extra': 1},
                    good | {'signature': base64.b64encode(b'forged').decode()},
                    good | {'payload': base64.b64encode(b'{}').decode()},
                    good | {'payload': '%%%'}):
            with self.subTest(env=env), self.assertRaises(ValueError):
                self.verify(env)
        for data in (b'{"decision":"allow","decision":"deny"}', b'{}', b'\xff'):
            with self.assertRaises(ValueError):
                self.verify(self.envelope(data))

    def test_rejects_untrusted_request_and_key(self):
        for key, value in [('event','pull_request'), ('ref_protected',False), ('deleted',True),
                           ('forced',True), ('repository_id',True), ('ref','refs/heads/main'),
                           ('sha','b'*39), ('run_id',True), ('attempt',2), ('run_number',0)]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.verify(event=self.event | {key:value})
        for change in ({'nonce':'wrong'}, {'nonce':'c'*64}, {'public_key':b'untrusted'},
                       {'key_sha256':'0'*64}, {'now':True}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.verify(**change)


if __name__ == '__main__':
    unittest.main()
