import json
import os
import tempfile
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch

from tools.release import local_delivery as delivery
from tools.release.preview_package import sha256


@patch.dict(os.environ, GITHUB_RUN_ID='7373', GITHUB_SHA='a'*40, AXIOM_BUILD_NUMBER='18')
class DeliveryTest(TestCase):
    def test_missing_duplicate_and_changed_handoffs_are_rejected(self):
        with tempfile.TemporaryDirectory() as temp, patch.dict(os.environ, GITHUB_WORKSPACE=temp):
            root = Path(temp)
            path = root/'payload.zip'
            path.write_bytes(b'checked')
            receipt = {path.name: sha256(path)}
            delivery.save(path, receipt[path.name])
            with self.assertRaises(FileExistsError):
                delivery.save(path, receipt[path.name])
            delivery.restore(receipt, root/'unchanged')
            self.assertEqual((root/'unchanged'/path.name).read_bytes(), path.read_bytes())
            archived = delivery.stage_path()/path.name
            archived.write_bytes(b'changed')
            with self.assertRaises(ValueError):
                delivery.restore(receipt, root/'changed')
            archived.unlink()
            with self.assertRaises(ValueError):
                delivery.restore(receipt, root/'absent')
            with self.assertRaises(ValueError):
                delivery.restore({'../payload.zip':receipt[path.name]}, root/'escape')

    def test_collect_rejects_different_revision_run_build_role_or_package(self):
        build = delivery.read_identity(delivery.REPO)
        expected = {role: dict(delivery.identity(), role=role, digests={
            name:'f'*64 for name in files | delivery.rn_names(role, build).keys()
        }) for role, files in delivery.ROLES.items()}
        self.assertEqual(sum(len(entry['digests']) for entry in expected.values()), 14)
        with tempfile.TemporaryDirectory() as temp, patch('tools.release.local_delivery.restore') as restore:
            for bad in [dict(run='7374'),dict(buildNumber=19),dict(revision='b'*40),
                        dict(role='web'),dict(digests={})]:
                changed = dict(expected, windows=dict(expected['windows'], **bad))
                with self.assertRaises(ValueError):
                    delivery.combine(changed, Path(temp)/'crossed')
            restore.assert_not_called()

    def test_tarball_checks_manifest_and_packaged_bytes(self):
        import tarfile
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            build = delivery.read_identity(delivery.REPO)
            name = '@mostorm/axiom-react-native'
            pkg = root/'package.json'
            pkg.write_text(json.dumps(dict(name=name, private=False, **build)))
            manifest = root/'manifest.json'
            manifest.write_text(json.dumps(dict(source_revision='a'*40,
                files={pkg.name:sha256(pkg)}, **delivery.manifest_identity(build))))
            def pack():
                with tarfile.open(root/'test.tgz', 'w:gz') as archive:
                    for f in (pkg, manifest):
                        archive.add(f, 'package/'+f.name)
                delivery.check_tarball(root/'test.tgz', name, 'a'*40, build)
            pack()
            pkg.write_text(pkg.read_text()+' ')
            with self.assertRaises(ValueError):
                pack()
