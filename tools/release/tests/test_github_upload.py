"""Mocked HTTPS only: no token, network or real release is touched."""
import io
import json
import unittest

from tools.release.github_upload import GitHubUpload


class Response:
    def __init__(self, status, body):
        self.status, self.body = status, body
    def read(self, limit):
        return json.dumps(self.body).encode()[:limit]


class Connection:
    def __init__(self, host, timeout):
        self.host, self.timeout, self.calls, self.closed = host, timeout, [], False
        self.response = Response(201, {'id': 17, 'name': 'sdk.zip', 'state': 'uploaded'})
    def request(self, method, path, body, headers):
        self.calls.append((method, path, body.read() if hasattr(body, 'read') else body, headers))
    def getresponse(self):
        return self.response
    def close(self):
        self.closed = True


class Upload(unittest.TestCase):
    def setUp(self):
        self.instances = []
        def create(host, timeout):
            item = Connection(host, timeout)
            self.instances.append(item)
            return item
        self.transport = GitHubUpload(42, 'synthetic-token', connection=create)

    def test_upload_only_creates_fixed_release_asset(self):
        self.transport.upload('sdk.zip', io.BytesIO(b'data'))
        connection = self.instances[-1]
        method, path, body, headers = connection.calls[0]
        self.assertEqual((connection.host, method, path, body),
                         ('uploads.github.com', 'POST', '/repos/Mostorm-Labs/axiom/releases/42/assets?name=sdk.zip', b'data'))
        self.assertEqual(headers['Content-Length'], '4')
        self.assertTrue(connection.closed)
        self.assertNotIn('clobber', path)

    def test_publish_changes_only_draft_flag(self):
        def factory(host, timeout):
            item = Connection(host, timeout)
            item.response = Response(200, {'id': 42, 'draft': False})
            self.instances.append(item)
            return item
        self.transport.connection = factory
        self.transport.publish()
        connection = self.instances[-1]
        method, path, body, _ = connection.calls[0]
        self.assertEqual((connection.host, method, path, body),
                         ('api.github.com', 'PATCH', '/repos/Mostorm-Labs/axiom/releases/42', b'{"draft":false}'))

    def test_request_cannot_forward_token_to_an_arbitrary_host(self):
        with self.assertRaises(ValueError):
            self.transport.request('evil.example', 'POST', '/assets?name=sdk.zip', b'bytes', {}, 201)
        self.assertFalse(self.instances)

    def test_bad_names_empty_payload_and_untrusted_response_fail(self):
        for name in ('../sdk.zip', '', 'x?y', 'x/y'):
            with self.subTest(name=name), self.assertRaises(ValueError):
                self.transport.upload(name, io.BytesIO(b'data'))
        with self.assertRaises(ValueError):
            self.transport.upload('sdk.zip', io.BytesIO(b''))
        def factory(host, timeout):
            item = Connection(host, timeout)
            item.response = Response(422, {'error': 'synthetic-token'})
            return item
        self.transport.connection = factory
        with self.assertRaises(ValueError) as error:
            self.transport.upload('sdk.zip', io.BytesIO(b'data'))
        self.assertNotIn('synthetic-token', str(error.exception))


if __name__ == '__main__':
    unittest.main()
