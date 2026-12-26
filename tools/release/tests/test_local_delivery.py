import io
import json
import subprocess
import tarfile
import zipfile
import os
import tempfile
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch

from tools.release import local_delivery as delivery
from tools.release.preview_package import sha256


# Local staging fixtures must not inherit the hosted producer's PORTABLE,
# recipient or signing context. The hosted exchange tests set those explicitly.
@patch.dict(os.environ, clear=True, GITHUB_RUN_ID='7373', GITHUB_SHA='a'*40, AXIOM_BUILD_NUMBER='18')
class DeliveryTest(TestCase):
    def setUp(self):
        # Replay the complete historical eight-coordinate plan on any checkout.
        self.enterContext(patch.object(delivery, 'release_plan', return_value={'reactNative', 'mcp'}))

    def test_hosted_staging_stays_local_to_the_job(self):
        with tempfile.TemporaryDirectory() as temp, patch.dict(os.environ, PORTABLE='true', RUNNER_TEMP=temp):
            with patch.dict(os.environ, RUNNER_ENVIRONMENT='self-hosted'), self.assertRaises(ValueError):
                delivery.stage_path()
            with patch.dict(os.environ, RUNNER_ENVIRONMENT='github-hosted'):
                self.assertEqual(delivery.stage_path(), Path(temp)/'axiom-delivery-7373')

    def test_check_the_actual_sdk_demo_and_rn_payloads_before_upload(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(delivery, 'verify_authenticode') as check:
            files = {name: Path(temp)/name for name in delivery.ROLES['windows']}
            with zipfile.ZipFile(files['axiom-sdk-windows.zip'], 'w') as z:
                z.writestr('bin/axiom.dll', b'sdk')
            with zipfile.ZipFile(files['axiom-demo-windows.zip'], 'w') as z:
                z.writestr('axiom.dll', b'sdk')
                z.writestr('axiom_example.exe', b'app')
            rn = Path(temp)/'rn.tgz'
            with tarfile.open(rn, 'w:gz') as t:
                member = tarfile.TarInfo('package/native/windows/bin/axiom.dll')
                member.size = 2
                t.addfile(member, io.BytesIO(b'rn'))
            checked = []
            check.side_effect = lambda f, ext: checked.append((f.read(), ext))
            delivery.verify_windows_payloads('windows', files)
            delivery.verify_windows_payloads('winrn', {rn.name: rn})
            self.assertEqual(checked, [(b'sdk', '.dll'), (b'sdk', '.dll'), (b'app', '.exe'), (b'rn', '.dll')])
            with zipfile.ZipFile(files['axiom-demo-windows.zip'], 'w') as z:
                z.writestr('axiom.dll', b'sdk')
            with self.assertRaises(ValueError):
                delivery.verify_windows_payloads('windows', files)

    def test_missing_pin_or_failed_authenticode_never_passes(self):
        with patch.dict(os.environ, {'SystemRoot':'system', 'AXIOM_STORE_TOKEN':'synthetic'}, clear=True), \
                patch.object(delivery.subprocess, 'run') as run:
            with self.assertRaises(ValueError):
                delivery.verify_authenticode(io.BytesIO(b'unsigned'), '.exe')
            run.assert_not_called()
            os.environ['WINDOWS_SIGNER_SHA256'] = 'a' * 64
            run.side_effect = subprocess.CalledProcessError(1, 'powershell')
            with self.assertRaises(subprocess.CalledProcessError):
                delivery.verify_authenticode(io.BytesIO(b'untrusted'), '.dll')
            script = run.call_args.args[0][-1]
            self.assertIn("Status -ne 'Valid'", script)
            self.assertIn('SignerCertificate.RawData', script)
            self.assertTrue(run.call_args.kwargs['check'])
            self.assertNotIn('AXIOM_STORE_TOKEN', run.call_args.kwargs['env'])
            self.assertFalse(Path(run.call_args.kwargs['env']['PAYLOAD']).exists())

    def test_missing_duplicate_and_changed_handoffs_are_rejected(self):
        with tempfile.TemporaryDirectory() as temp, patch.dict(os.environ, RUNNER_TEMP=str(Path(temp)/'_temp')):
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
        self.assertEqual(sum(len(entry['digests']) for entry in expected.values()), 15)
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

    def test_aggregate_after_checkout_and_runner_temp_cleanup(self):
        from tools.release.tests.test_consumer_package import REVISION, rn_package_fixtures, web_windows_archives
        from tools.release.consumer_package import package_native
        from tempfile import TemporaryDirectory
        import tarfile
        with TemporaryDirectory() as temp:
            root = Path(temp)
            with patch.dict(os.environ, RUNNER_TEMP=str(root/'_temp'), GITHUB_SHA=REVISION,
                            GITHUB_WORKSPACE=str(root/'repo'/'repo')):
                with TemporaryDirectory(dir=root) as work:
                    # The checkout and runner temp trees disappear before the next job.
                    checkout = Path(os.environ['GITHUB_WORKSPACE'])
                    checkout.mkdir(parents=True)
                    scratch = Path(os.environ['RUNNER_TEMP'])
                    scratch.mkdir()
                    build = delivery.read_identity(delivery.REPO)
                    version = build['version']
                    rn_package_fixtures(root/'packages', version, 18)
                    release = root/'release'
                    package_native(root/'packages', release, delivery.REPO, REVISION)
                    web_windows_archives(root, release, version, 18)
                    (release/delivery.MCP_ARCHIVE).write_bytes(b'tested MCP')
                    receipts = {}
                    for role, archives in delivery.ROLES.items():
                        digests = {}
                        for name, package in delivery.rn_names(role, build).items():
                            pkg = Path(work)/'package.json'
                            pkg.write_text(json.dumps(dict(name=package, private=False, **build)))
                            manifest = Path(work)/'manifest.json'
                            manifest.write_text(json.dumps(dict(source_revision=REVISION,
                                files={pkg.name:sha256(pkg)}, **delivery.manifest_identity(build))))
                            with tarfile.open(release/name, 'w:gz') as tar:
                                for f in (pkg, manifest):
                                    tar.add(f, 'package/'+f.name)
                        for name in archives | delivery.rn_names(role, build).keys():
                            digests[name] = sha256(release/name)
                            delivery.save(release/name, digests[name])
                        receipts[role] = dict(delivery.identity(), role=role, digests=digests)
                    checkout.rmdir()
                    scratch.rmdir()
                result = delivery.combine(receipts, root/'verified')
                self.assertEqual(len(result), 17)
                delivery.restore(result, root/'published-copy')
                info = json.loads((root/'published-copy/release.json').read_text())
                self.assertEqual(info['sdk_version'], version+'.18')
                self.assertEqual(len(info['assets']), 9)
