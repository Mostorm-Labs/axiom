import io
import json
import os
from pathlib import Path
import tarfile
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch

from tools.release import mcp_package as mcp, protocol_registry as registry
from tools.ci.classify import classify

ROOT = Path(__file__).resolve().parents[3]


class McpReleaseTest(TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.archive = Path(temp.name) / mcp.ARCHIVE
        self.package = mcp.metadata(ROOT/'packages/axiom-mcp')

    def write(self, package, files=mcp.REQUIRED):
        with tarfile.open(self.archive, 'w:gz') as tar:
            for name in sorted(files | {'package.json'}):
                data = json.dumps(package).encode() if name == 'package.json' else b'content'
                member = tarfile.TarInfo('package/' + name)
                member.size = len(data)
                tar.addfile(member, io.BytesIO(data))

    def test_only_clean_dist_with_real_dependency_is_accepted(self):
        self.write(self.package)
        mcp.verify(self.archive, self.package)
        for files in (mcp.REQUIRED - {'dist/files.py'}, mcp.REQUIRED - {'dist/windows_files.py'},
                      mcp.REQUIRED | {'dist/../key'},
                      mcp.REQUIRED | {'node_modules/sdk.js'}):
            self.write(self.package, files)
            with self.assertRaises(ValueError):
                mcp.verify(self.archive, self.package)
        self.write(dict(self.package, dependencies={'@mostorm/axiom': 'file:temp'}))
        with self.assertRaises(ValueError):
            mcp.verify(self.archive, self.package)

    def test_package_matches_tested_output(self):
        self.write(self.package)
        root = self.archive.parent
        (root/'dist').mkdir()
        for name in mcp.REQUIRED:
            (root/name).write_bytes(b'content')
        mcp.verify(self.archive, self.package, root)
        (root/'dist/server.js').write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError, 'differs'):
            mcp.verify(self.archive, self.package, root)

    @patch.dict(os.environ, NODE_AUTH_TOKEN='fixture')
    def test_same_version_requires_identical_integrity(self):
        self.write(self.package)
        version = self.package['version']
        info = dict(name=mcp.NAME, version=version)
        info['dist.integrity'] = registry.integrity(self.archive)
        with patch.object(registry, 'npm') as npm, patch.object(registry, 'get_json') as view:
            npm.return_value.returncode = 0
            view.side_effect = [info, {'latest': version}, dict(info, version='0.0.0')]
            self.assertEqual(registry.publish_exact(self.archive, version, 'latest', name=mcp.NAME),
                             'already-published-identical')
            self.assertIn(mcp.NAME+'@'+version, view.call_args_list[0].args)
            with self.assertRaises(RuntimeError):
                registry.publish_exact(self.archive, version, 'latest', name=mcp.NAME)
            self.assertEqual([c.args for c in npm.call_args_list], [('whoami',), ('whoami',)])

    def test_mcp_is_gated_by_web_and_verified_payload(self):
        workflow = (ROOT/'.github/workflows/sdk-execute.yml').read_text()
        job = workflow.split('  publish-mcp:\n')[1].split('  publish-protocol:')[0]
        self.assertIn('needs: [mac-owner, publish-npm, verify-release]', job)
        self.assertIn('Restore exactly the approved bytes', job)
        self.assertNotIn('npm pack', job)
        self.assertIn('release', classify(['.github/workflows/sdk-preview-release.yml']))
        self.assertIn('mcp', classify(['tools/release/mcp_package.py']))
