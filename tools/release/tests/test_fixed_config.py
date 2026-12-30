"""Fixed public configuration; no private identities or network."""
import unittest
from unittest.mock import patch

from tools.release import fixed_config
from tools.release.tests import test_tag_snapshot as _fixture_test_tag_snapshot


class FixedConfig(unittest.TestCase):
    def test_retention_defaults_to_seven_and_respects_repository_limit(self):
        for requested, limit, expected in (('', '90', 7), ('14', '90', 14),
                                           ('14', '5', 5), ('7', '7', 7)):
            self.assertEqual(fixed_config.retention(requested, limit), expected)
        for requested, limit in (('0', '90'), ('01', '90'), ('-1', '90'), ('366', '90'),
                                 ('nan', '90'), ('7', ''), ('7', '0')):
            with self.subTest(requested=requested, limit=limit), self.assertRaises(ValueError):
                fixed_config.retention(requested, limit)

    def setUp(self):
        fixture = _fixture_test_tag_snapshot.TagSnapshot()
        fixture.setUp()
        self.event = fixture.event
        self.admission = {'version': '3.1.0', 'sha': fixture.fixture.sha}
        self.recipient = 'age1' + 'a' * 58

    def resolve(self, event=None, admission=None, recipient=None):
        with patch.object(fixed_config.registry_preflight, 'coordinates_at', return_value={
                fixed_config.registry_preflight.WEB: '3.1.0', fixed_config.registry_preflight.PROTOCOL: '3.1.0',
                fixed_config.registry_preflight.MCP: '3.1.0'}):
            return fixed_config.resolve(self.event if event is None else event,
                                        self.admission if admission is None else admission,
                                        self.recipient if recipient is None else recipient)

    def test_accepted_public_config(self):
        self.assertEqual(self.resolve(), {'recipient': self.recipient, 'include_mcp': True})

    def test_source_coordinates_must_match_the_admitted_version(self):
        with patch.object(fixed_config.registry_preflight, 'coordinates_at', return_value={
                fixed_config.registry_preflight.WEB: '3.2.0',
                fixed_config.registry_preflight.PROTOCOL: '3.2.0'}) as coordinates:
            with self.assertRaises(ValueError):
                fixed_config.resolve(self.event, self.admission, self.recipient)
            coordinates.assert_called_once_with(self.admission['sha'])

    def test_rejects_wrong_event_or_absent_recipient(self):
        for key, value in [('event', 'pull_request'), ('repository', 'other/repo'),
                           ('repository_id', True), ('ref', 'refs/heads/main'), ('sha', 'b'*40),
                           ('attempt', 0), ('run_id', 0), ('run_number', True), ('actor', ''), ('triggering_actor', '')]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.resolve(event=self.event | {key:value})
        for admission in ({}, {'version': '3.1.1', 'sha': 'a'*40},
                          {'version': '3.1.0', 'sha': 'b'*40}):
            with self.subTest(admission=admission), self.assertRaises(ValueError):
                self.resolve(admission=admission)
        for recipient in ('', 'age1bad', 'secret'):
            with self.subTest(recipient=recipient), self.assertRaises(ValueError):
                self.resolve(recipient=recipient)


if __name__ == '__main__':
    unittest.main()
