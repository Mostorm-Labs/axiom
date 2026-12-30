import hashlib
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release import registry_candidates, registry_preflight
from tools.release.tests.test_release_recovery_e2e import InMemoryGitHub


class RegistryCandidatesTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.world = InMemoryGitHub(self.root)
        self.delivery = self.root/'delivery'
        self.delivery.mkdir()
        (self.delivery/'axiom-sdk-js.zip').write_bytes(b'web zip')
        self.payload = {'files':{'axiom-sdk-js.zip':hashlib.sha256(b'web zip').hexdigest()}}
        self.protocol = b'protocol packet'
        self.coordinates = {registry_preflight.WEB:'3.1.0', registry_preflight.PROTOCOL:'3.1.0'}

    def prepare(self, *, output='registry', protocol_validator=None):
        def pack(root, *args):
            (root/'mostorm-axiom-3.1.0.tgz').write_bytes(b'web tarball')
        def restore(entries, folder):
            (folder/'candidate.tgz').write_bytes(self.protocol)
        packet = ({'candidate.tgz':hashlib.sha256(self.protocol).hexdigest()}, '55:'+'a'*64)
        with patch.object(registry_candidates.registry_preflight, 'coordinates', return_value=self.coordinates), \
                patch.object(registry_candidates.npm_publish, 'prepare_package', return_value={'version':'3.1.0','buildNumber':250}), \
                patch.object(registry_candidates.web_first, 'command', side_effect=pack), \
                patch.object(registry_candidates.web_first, 'consume') as consume, \
                patch.object(registry_candidates.protocol_packet, 'collect', return_value=packet), \
                patch.object(registry_candidates.exchange, 'restore', side_effect=restore), \
                patch.object(registry_candidates.protocol_package, 'validate_archive',
                             side_effect=protocol_validator or (lambda *_:('3.1.0','latest'))):
            result = registry_candidates.prepare(identity=self.world.identity, facts=self.world.facts,
                delivery=self.delivery, payload=self.payload, directory=self.root/output, api=lambda _:None)
            consume.assert_called_once()
            return result

    def test_exact_derived_candidates(self):
        result = self.prepare()
        self.assertEqual(set(result), set(self.coordinates))
        self.assertEqual(result[registry_preflight.PROTOCOL]['sha256'], hashlib.sha256(self.protocol).hexdigest())

    def test_changed_or_missing_source_stops_preparation(self):
        (self.delivery/'axiom-sdk-js.zip').write_bytes(b'changed')
        with self.assertRaises(ValueError): self.prepare()
        (self.delivery/'axiom-sdk-js.zip').write_bytes(b'web zip')
        self.coordinates[registry_preflight.MCP] = '3.1.0'
        with self.assertRaises(ValueError): self.prepare(output='retry')

    def test_github_token_is_not_passed_to_protocol_validation(self):
        def validate(*_):
            for name in ('GH_TOKEN', 'AXIOM_SEALED_IDENTITY', 'WECOM_ROBOTS_KEY'):
                self.assertNotIn(name, os.environ)
            return '3.1.0', 'latest'
        with patch.dict(os.environ, {'GH_TOKEN':'synthetic', 'AXIOM_SEALED_IDENTITY':'synthetic-age',
                                     'WECOM_ROBOTS_KEY':'synthetic-wecom'}):
            self.prepare(protocol_validator=validate)
            self.assertEqual(os.environ['GH_TOKEN'], 'synthetic')
