import base64
import hashlib
import io
import os
import unittest
from unittest.mock import patch

from tools.release import registry_readback


class RegistryReadbackTests(unittest.TestCase):
    def setUp(self):
        self.name, self.version, self.data = '@mostorm/axiom-protocol', '3.1.0', b'fixture archive'
        self.integrity = 'sha512-' + base64.b64encode(hashlib.sha512(self.data).digest()).decode()
        self.item = {'name': self.name, 'version': self.version, 'buildNumber': 71,
                     'dist': {'integrity': self.integrity,
                              'tarball': 'https://npm.nearhub.cc/@mostorm/axiom-protocol/-/axiom-protocol-3.1.0.tgz'}}
        self.package = {'name': self.name, 'versions': {self.version: self.item},
                        'dist-tags': {'latest': self.version}}

    def verify(self, package=None, item=None, data=None, status=200):
        paths = {'/@mostorm%2faxiom-protocol': (200, package if package is not None else self.package),
                 '/@mostorm%2faxiom-protocol/3.1.0': (200, item if item is not None else self.item)}
        class Response(io.BytesIO):
            pass
        response = Response(self.data if data is None else data)
        response.status = status
        class Connection:
            def __init__(self, host, timeout):
                self.host, self.timeout = host, timeout
            def request(self, method, path, headers):
                assert (self.host, method, path) == ('npm.nearhub.cc', 'GET',
                    '/@mostorm/axiom-protocol/-/axiom-protocol-3.1.0.tgz')
                assert headers['Authorization'] == 'Bearer synthetic'
            def getresponse(self):
                return response
            def close(self):
                response.close()
        with patch.dict(os.environ, {'NODE_AUTH_TOKEN': 'synthetic'}):
            return registry_readback.verify(self.name, self.version, self.integrity, build=71,
                                             read=paths.__getitem__, connection=Connection)

    def test_valid_exact_metadata_and_bytes(self):
        self.verify()

    def test_later_latest_allows_exact_historical_readback_without_mutation(self):
        newer = self.package | {'dist-tags':{'latest':'3.2.0'},
                                'versions':self.package['versions'] | {'3.2.0':{}}}
        self.verify(package=newer)

    def test_changed_bytes_redirect_or_metadata_fail(self):
        for options in ({'data': b'other'}, {'status': 302},
                        {'item': self.item | {'buildNumber': 72}},
                        {'item': self.item | {'dist': self.item['dist'] | {'tarball': 'https://example.org/a'}}},
                        {'package': self.package | {'dist-tags': {'latest': '3.0.0'}}}):
            with self.subTest(options=options), self.assertRaises(ValueError):
                self.verify(**options)

    def test_no_credentials_and_wrong_identity_stop_before_network(self):
        with patch.dict(os.environ, {}, clear=True), self.assertRaises(ValueError):
            registry_readback.verify(self.name, self.version, self.integrity, read=lambda _: self.fail('network'))
        with patch.dict(os.environ, {'NODE_AUTH_TOKEN': 'synthetic'}), self.assertRaises(ValueError):
            registry_readback.verify('@other/package', self.version, self.integrity, read=lambda _: self.fail('network'))
