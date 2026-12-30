"""Offline fixture. Never invoke a registry or supply credentials."""
import json
import os
from pathlib import Path
import shutil
import tarfile
import tempfile
import unittest
from unittest.mock import patch

from tools.release import single_preview as p
from tools.release.tests import test_npm_publish as fixtures


class SinglePreview(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.sha = fixtures.REVISION
        assets = self.root / 'assets'
        assets.mkdir()
        archive = fixtures.NpmPublicationTest().archive(assets, metadata={'version': '2.12.0', 'buildNumber': 17})
        archive = archive.rename(assets / p.w.web.ARCHIVE)
        source = self.root / 'fixture'
        self.version = p.prepare_web_preview(archive, source, self.sha, 17, '42', '1')
        self.tar = self.root / 'web-preview' / f'mostorm-axiom-{self.version}.tgz'
        self.tar.parent.mkdir()
        with tarfile.open(self.tar, 'w:gz') as package:
            package.add(source, arcname='package')
        receipt = self.root / 'build/evidence/npm-preview.json'
        receipt.parent.mkdir(parents=True)
        receipt.write_text(json.dumps(dict(version=self.version, filename=self.tar.name,
                              source_revision=self.sha, sha256=p.w.web.sha256(self.tar))))
        self.enterContext(patch.dict(os.environ, PREVIEW_RECEIPT=p.w.web.sha256(receipt)))
        self.before = dict(status='absent', tags={'latest': '2.10.12'})
        self.after = dict(status='present', dist=dict(integrity=p.w.web.digest(self.tar)))
        self.enterContext(patch.object(p, 'readback', side_effect=[self.before, self.after]))
        self.enterContext(patch.object(p, 'npm_read', side_effect=self.read))
        self.consume = self.enterContext(patch.object(p.w.web, 'consume'))
        self.write = self.enterContext(patch.object(p.subprocess, 'run'))
        self.calls = 0

    def read(self, operation, *args):
        self.calls += 1
        if 'dist.tarball' in args:
            return json.dumps(f'https://npm.nearhub.cc/@mostorm/axiom/-/axiom-{self.version}.tgz')
        if operation == 'pack':
            shutil.copyfile(self.tar, self.root / self.tar.name)
            return json.dumps([dict(filename=self.tar.name)])
        return json.dumps({'latest': '2.10.12', **({'web-preview': self.version} if self.calls > 1 else {})})

    def send(self):
        p.deliver(self.root, self.sha, 17, '42')

    def test_one_write_even_on_timeout(self):
        self.write.side_effect = p.subprocess.TimeoutExpired('fixture', 1)
        self.send()
        self.write.assert_called_once()
        command = self.write.call_args.args[0]
        self.assertEqual(command[:3], ['npm', 'publish', str(self.tar)])
        for arg in ('--tag=web-preview', '--access=restricted', '--registry=https://npm.nearhub.cc/',
                    '--ignore-scripts', '--fetch-retries=0'):
            self.assertIn(arg, command)
        self.assertEqual(self.consume.call_count, 2)

    def test_occupied(self):
        self.before['status'] = 'present'
        with self.assertRaises(ValueError):
            self.send()
        self.write.assert_not_called()

    def test_changed_archive(self):
        self.tar.write_bytes(b'changed')
        with self.assertRaises(ValueError):
            self.send()
        self.write.assert_not_called()

    def test_bad_readback(self):
        self.after['dist']['integrity'] = 'wrong'
        with self.assertRaises(ValueError):
            self.send()
        self.write.assert_called_once()

    def test_isolated_dispatch(self):
        text = (p.w.web.ROOT / '.github/workflows/sdk-preview-release.yml').read_text()
        sdk, route = text.split('\n  preview-source:\n')
        route, formal = route.split('\n  web-only:\n')
        self.assertIn('single-preview.yml@main', route)
        route = route.split('    secrets:')[0] + (p.w.web.ROOT / '.github/workflows/single-preview.yml').read_text()
        self.assertIn("if: inputs.web_preview != 'single'", sdk)
        self.assertIn("inputs.web_preview == 'off'", formal)
        for guard in ("inputs.web_preview == 'single'", "github.ref == 'refs/heads/web-release/2.12.0'",
                      "github.ref_protected", "github.run_attempt == 1", "inputs.reviewed_sha == github.sha",
                      "!inputs.web_only", "!inputs.publish_release", "!inputs.protocol_publish",
                      "!inputs.protocol_validate", "!inputs.browser_probe_only", "needs: preview-source",
                      "environment: axiom-web-release-2120", "--npm-preview-dir", "github.run_number"):
            self.assertIn(guard, route)
        for forbidden in ('upload-artifact', 'sdk-execute', 'notify', 'protocol_package', 'web_only publish',
                          'continue-on-error', 'latest', 'WECOM', 'STORE_TOKEN', 'NIGHTLY'):
            self.assertNotIn(forbidden, route)
        self.assertEqual(route.count('secrets.'), 1)
        self.assertEqual(route.count('single_preview source'), 2)
        self.assertLess(route.rindex('single_preview source'), route.index('secrets.AXIOM_NPM_TOKEN'))

    def test_exact_source_and_unique_dispatch(self):
        branch = dict(commit=dict(sha=self.sha), protected=True)
        run = dict(id=42, run_number=17, head_sha=self.sha, head_branch=p.w.BRANCH,
                   event='workflow_dispatch', run_attempt=1, repository=dict(id=1306396623))
        page = dict(total_count=1, workflow_runs=[run])
        owner = dict(id=136231429, login='luckievan', type='User')
        pr = dict(merged=True, merge_commit_sha=self.sha, base=dict(ref='main', sha=p.BASE),
                  head=dict(sha='head', repo=dict(id=1306396623)), user=owner, merged_by=owner)
        commit = dict(sha=self.sha, verification=dict(verified=True), parents=[dict(sha=p.BASE), dict(sha='head')])
        prior = {'.github/workflows/web-only.yml', 'docs/sdk-version-pr.md', 'tools/ci/classify.py',
                 'tools/release/tests/test_web_2120.py', 'tools/release/web_2120.py'}

        def check(extra=()):
            with patch.object(p.w, 'controls'), patch.object(p.w, 'api', side_effect=[branch, branch, page, pr, commit]), \
                    patch.dict(os.environ, GITHUB_RUN_ID='42', AXIOM_BUILD_NUMBER='17'), \
                    patch.object(p.subprocess, 'check_output', side_effect=[
                        '\n'.join(p.FILES), '\n'.join(p.FILES | prior | set(extra))]):
                p.source(self.sha)
        check()
        for obj, diff in [(branch, dict(protected=False)), (run, dict(run_attempt=2)),
                          (page, dict(total_count=2)), (commit, dict(verification=dict(verified=False))),
                          (commit, dict(parents=commit['parents'][::-1])), (run, dict(run_number=18))]:
            with patch.dict(obj, diff), self.assertRaises(ValueError):
                check()
        with self.assertRaises(ValueError):
            check(['sdk/web/axiom.mjs'])
