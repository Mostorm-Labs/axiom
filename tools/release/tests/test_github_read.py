"""Mocked responses only; no real GitHub or storage request."""
import json
import unittest

from tools.release.github_read import GitHubRead, GitHubPermissionError, GitHubResponseError, GitHubTransportError


class Response:
    def __init__(self, status, body=b'', location=None):
        self.status, self.body, self.location = status, body, location
    def getheader(self, name):
        return self.location if name == 'Location' else None
    def read(self, limit):
        return self.body[:limit]


class Connection:
    def __init__(self, host, timeout, response, calls):
        self.host, self.response, self.calls = host, response, calls
    def request(self, method, path, headers):
        self.calls.append((self.host, method, path, headers))
    def getresponse(self):
        return self.response
    def close(self):
        pass


class Read(unittest.TestCase):
    def setUp(self):
        self.calls, self.responses = [], []
        self.reader = GitHubRead('synthetic-token', connection=lambda host, timeout:
                                 Connection(host, timeout, self.responses.pop(0), self.calls))

    def test_api_and_redirected_download_do_not_forward_token(self):
        self.responses.append(Response(200, json.dumps({'id': 9}).encode()))
        self.assertEqual(self.reader.api('actions/artifacts/9'), {'id': 9})
        self.responses.extend([Response(302, location='https://release-assets.githubusercontent.com/a?sig=synthetic'),
                               Response(200, b'manifest')])
        self.assertEqual(self.reader.asset(7), b'manifest')
        self.assertEqual(self.calls[-2][3]['Accept'], 'application/octet-stream')
        self.assertEqual(self.calls[-1][0], 'release-assets.githubusercontent.com')
        self.assertNotIn('Authorization', self.calls[-1][3])
        self.assertIn('Authorization', self.calls[-2][3])

    def test_redirects_require_pinned_host_https_and_signature(self):
        for url in ('http://release-assets.githubusercontent.com/a?sig=x',
                    'https://release-assets.githubusercontent.com.evil/a?sig=x',
                    'https://user@release-assets.githubusercontent.com/a?sig=x',
                    'https://release-assets.githubusercontent.com/a',
                    'https://release-assets.githubusercontent.com/a?sig=x#frag'):
            self.responses.append(Response(302, location=url))
            with self.subTest(url=url), self.assertRaises(ValueError):
                self.reader.asset(7)
        self.assertEqual(len(self.calls), 5)

    def test_actions_zip_negotiates_redirect_then_reads_uncredentialed_bytes(self):
        self.responses.extend([Response(302, location='https://productionresultsxyz.blob.core.windows.net/a?sig=x'),
                               Response(200, b'original manifest zip')])
        self.assertEqual(self.reader.artifact(7), b'original manifest zip')
        first, storage = self.calls
        self.assertEqual(first[2], '/repos/Mostorm-Labs/axiom/actions/artifacts/7/zip')
        self.assertEqual(first[3]['Accept'], 'application/vnd.github+json')
        self.assertIn('Authorization', first[3])
        self.assertEqual(storage[3]['Accept'], 'application/octet-stream')
        self.assertNotIn('Authorization', storage[3])

    def test_actions_blob_and_unexpected_second_redirect(self):
        self.responses.extend([Response(302, location='https://productionresultsxyz.blob.core.windows.net/a?sig=x'),
                               Response(302, location='https://evil/a?sig=x')])
        with self.assertRaises(ValueError):
            self.reader.artifact(7)
        self.assertNotIn('Authorization', self.calls[-1][3])

    def test_request_cannot_forward_token_to_untrusted_host(self):
        with self.assertRaises(ValueError):
            self.reader.request('evil.example', '/x', token='synthetic-token', accept='application/json', limit=100)
        self.assertFalse(self.calls)

    def test_no_arbitrary_api_or_bad_identity(self):
        for path in ('../other', 'releases/x#bad', 'https://evil'):
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.reader.api(path)
        for value in ('', 'with space', None):
            with self.subTest(value=value), self.assertRaises(ValueError):
                GitHubRead(value)
        self.assertFalse(self.calls)

    def test_failures_are_classified_without_response_contents(self):
        for status, error in ((401, GitHubPermissionError), (403, GitHubPermissionError),
                              (500, GitHubResponseError)):
            self.responses.append(Response(status, b'sensitive fixture'))
            with self.assertRaises(error) as result:
                self.reader.api('branches/main')
            self.assertNotIn('sensitive fixture', str(result.exception))
        class Broken(Connection):
            def getresponse(self):
                raise OSError('sensitive fixture')
        reader = GitHubRead('synthetic-token', connection=lambda host, timeout: Broken(host, timeout, None, []))
        with self.assertRaises(GitHubTransportError) as result:
            reader.api('branches/main')
        self.assertNotIn('sensitive fixture', str(result.exception))


if __name__ == '__main__':
    unittest.main()
