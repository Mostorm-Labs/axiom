"""Draft creation uses synthetic API responses and an in-memory transport only."""
import copy
import json
import unittest

from tools.release import batch_manifest, draft_start, github_draft
from tools.release.tests import test_recovery_state as _fixture_test_recovery_state


class DraftStart(unittest.TestCase):
    def setUp(self):
        fixture = _fixture_test_recovery_state.RecoveryState()
        fixture.setUp()
        self.fixture = fixture
        self.template = copy.deepcopy(fixture.paths['releases?per_page=100&page=1'][0])
        fixture.paths['releases?per_page=100&page=1'] = []
        fixture.paths['releases/10/assets?per_page=100&page=1'] = []
        self.calls = []

    def create(self, identity, data):
        self.calls.append((identity, data))
        self.assertEqual(data, self.fixture.batch.data)
        self.fixture.paths['releases?per_page=100&page=1'].append(copy.deepcopy(self.template))

    def establish(self, **changes):
        f, batch = self.fixture, self.fixture.batch
        values = dict(identity=batch.identity, facts=f.facts, digests=batch.digests, expected=set(batch.digests),
                      api=lambda path:copy.deepcopy(f.paths[path]), artifact_bytes=lambda _:batch.archive,
                      asset_bytes=lambda _:batch.data, create=self.create)
        return draft_start.establish(**(values | changes))

    def test_create_once_then_authenticate_empty_draft(self):
        self.assertEqual(self.establish()['release']['id'], 10)
        self.assertEqual(len(self.calls), 1)
        self.assertEqual(self.establish()['release']['id'], 10)
        self.assertEqual(len(self.calls), 1)

    def test_lost_ack_uses_readback_and_never_repeats_create(self):
        def timeout(identity, data):
            self.create(identity, data)
            raise TimeoutError('lost acknowledgement')
        self.assertEqual(self.establish(create=timeout)['release']['id'], 10)
        self.assertEqual(len(self.calls), 1)
        self.fixture.paths['releases?per_page=100&page=1'].clear()
        with self.assertRaises(TimeoutError):
            self.establish(create=lambda *_: (_ for _ in ()).throw(TimeoutError('not observed')))

    def test_invalid_original_run_artifact_or_foreign_draft_never_writes(self):
        with self.assertRaises(ValueError):
            self.establish(artifact_bytes=lambda _:b'forged')
        facts = copy.deepcopy(self.fixture.facts)
        facts['regression']['result'] = 'cancelled'
        with self.assertRaises(ValueError):
            self.establish(facts=facts)
        foreign = self.template | {'body':'foreign'}
        self.fixture.paths['releases?per_page=100&page=1'].append(foreign)
        with self.assertRaises(ValueError):
            self.establish()
        self.assertEqual(self.calls, [])

    def test_tag_drift_immediately_before_create_stops(self):
        calls = 0
        def api(path):
            nonlocal calls
            value = copy.deepcopy(self.fixture.paths[path])
            if path == 'git/ref/tags/v3.1.0':
                calls += 1
                if calls == 2:
                    value['object']['sha'] = 'f'*40
            return value
        with self.assertRaises((ValueError, KeyError)):
            self.establish(api=api)
        self.assertEqual(self.calls, [])


class DraftTransport(unittest.TestCase):
    def test_only_fixed_draft_create_request_is_sent(self):
        fixture = _fixture_test_recovery_state.RecoveryState()
        fixture.setUp()
        identity, data = fixture.batch.identity, fixture.batch.data
        calls = []
        class Connection:
            def __init__(self, host, timeout):
                self.host = host
            def request(self, method, path, body, headers):
                calls.append((self.host,method,path,json.loads(body),headers))
            def getresponse(self):
                class Response:
                    status = 201
                    def read(self, _):
                        return json.dumps(calls[-1][3] | {'id':10}).encode()
                return Response()
            def close(self): pass
        transport = github_draft.GitHubDraft('synthetic-token', connection=Connection)
        self.assertEqual(transport.create(identity, data), 10)
        host, method, path, body, _ = calls[0]
        self.assertEqual((host,method,path), ('api.github.com','POST','/repos/Mostorm-Labs/axiom/releases'))
        self.assertEqual(body['body'], batch_manifest.release_body(identity, data))
        self.assertEqual((body['draft'],body['prerelease'],body['target_commitish']), (True,False,identity['sha']))
        with self.assertRaises(ValueError):
            transport.create(identity | {'sha':'bad'}, data)
        self.assertEqual(len(calls), 1)
