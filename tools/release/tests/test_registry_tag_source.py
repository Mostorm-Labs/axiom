"""Exact tagged source fixtures; no network or real registry credentials."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

from tools.release import registry_preflight as registry


class TaggedCoordinates(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.git('init', '-q')
        self.git('config', 'user.name', 'Fixture')
        self.git('config', 'user.email', 'fixture@example.invalid')

    def git(self, *args):
        return subprocess.check_output(['git', *args], cwd=self.root, text=True).strip()

    def commit(self, version, mcp):
        config = {'registry': 'https://npm.nearhub.cc/', 'access': 'restricted', 'tag': 'latest'}
        files = {
            'sdk/version.json': {'version': version},
            'sdk/release-plan.json': {'mcp': version} if mcp else {},
            'sdk/web/package.json': {'name': registry.WEB, 'version': version, 'publishConfig': config},
            'sdk/protocol/package.json': {'name': registry.PROTOCOL, 'version': '0.0.0', 'publishConfig': config},
            'packages/axiom-mcp/package.json': {'name': registry.MCP, 'version': version},
        }
        for name, value in files.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(json.dumps(value))
        self.git('add', '.')
        self.git('commit', '-qm', version)
        return self.git('rev-parse', 'HEAD')

    def test_reads_old_tag_after_main_and_release_scope_advance(self):
        old = self.commit('3.1.0', mcp=True)
        new = self.commit('3.2.0', mcp=False)
        self.assertEqual(registry.coordinates_at(old, repository=self.root),
                         {registry.WEB:'3.1.0', registry.PROTOCOL:'3.1.0', registry.MCP:'3.1.0'})
        self.assertEqual(registry.coordinates_at(new, repository=self.root),
                         {registry.WEB:'3.2.0', registry.PROTOCOL:'3.2.0'})

    def test_missing_symlink_or_invalid_revision_is_rejected(self):
        old = self.commit('3.1.0', mcp=False)
        path = self.root / 'sdk/version.json'
        path.unlink()
        path.symlink_to('release-plan.json')
        self.git('add', '.')
        self.git('commit', '-qm', 'invalid source')
        for revision in (self.git('rev-parse', 'HEAD'), 'refs/heads/main', 'f'*40):
            with self.subTest(revision=revision), self.assertRaises(ValueError):
                registry.coordinates_at(revision, repository=self.root)
        self.assertEqual(registry.coordinates_at(old, repository=self.root)[registry.WEB], '3.1.0')


if __name__ == '__main__':
    unittest.main()
