import json
import unittest

from tools.release.notification_status import NotificationStatus


class NotificationStatusTests(unittest.TestCase):
    def setUp(self):
        self.calls = []
        self.status = []
        owner = self
        class Response:
            status = 201
            def __init__(self, data): self.data = data
            def read(self, _): return json.dumps(self.data).encode()
        class Connection:
            def __init__(self, host, timeout):
                if host != 'api.github.com': raise AssertionError('unexpected host')
            def request(self, method, path, *, body, headers):
                owner.calls.append((method, path, json.loads(body), headers))
                self.response = Response(json.loads(body) | {'id': len(owner.calls)})
            def getresponse(self): return self.response
            def close(self): pass
        self.store = NotificationStatus('synthetic', 'a'*40, 42, connection=Connection)
        self.store.reader.api = lambda path: list(self.status)
        self.context = 'axiom-release-notification/' + 'b'*64

    def item(self, ident, state):
        return dict(id=ident, context=self.context, state=state, target_url=self.store.url,
                    creator={'id':41898282, 'login':'github-actions[bot]'})

    def test_write_uses_only_fixed_commit_and_states(self):
        self.store.write(self.context, 'pending')
        method, path, body, headers = self.calls[0]
        self.assertEqual((method, path), ('POST', '/repos/Mostorm-Labs/axiom/statuses/'+'a'*40))
        self.assertEqual((body['state'], body['context'], body['target_url']), ('pending', self.context, self.store.url))
        self.assertEqual(headers['Authorization'], 'Bearer synthetic')
        with self.assertRaises(ValueError): self.store.write(self.context, 'error')
        with self.assertRaises(ValueError): self.store.write('foreign', 'pending')

    def test_history_authenticates_and_orders_claims(self):
        self.status = [self.item(2, 'success'), self.item(1, 'pending')]
        self.assertEqual(self.store.claims(self.context), ['pending','success'])
        self.status[0]['creator']['id'] = 99
        with self.assertRaises(ValueError): self.store.claims(self.context)
