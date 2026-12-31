"""Offline playback. AXIOM_TEST_AGE_DIR selects a separately verified real age and age-keygen."""
from contextlib import ExitStack
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import tarfile
from unittest import TestCase
from unittest.mock import patch
import zipfile

from tools.release import exchange as x, local_delivery as delivery, registry_receipt as receipt

RUN = '4321'
SHA = 'a' * 40
TAG = 'refs/tags/v' + delivery.read_identity(delivery.REPO, {})['version']
ENV = dict(GITHUB_REPOSITORY=x.REPO, GITHUB_REPOSITORY_ID='1306396623', GITHUB_RUN_ID=RUN,
           GITHUB_SHA=SHA, GITHUB_RUN_NUMBER='123', GITHUB_RUN_ATTEMPT='1', GITHUB_REF=TAG,
           GITHUB_REF_PROTECTED='true', GITHUB_EVENT_NAME='push',
           GITHUB_WORKFLOW_REF=x.REPO + '/.github/workflows/sdk-preview-release.yml@' + TAG,
           GITHUB_JOB='verify-release', RUNNER_OS='Linux', RUNNER_ARCH='X64', RUNNER_ENVIRONMENT='github-hosted', AXIOM_BUILD_NUMBER='123',
           AXIOM_RECIPIENT='age1' + 'a'*58, GH_TOKEN='fixture', PORTABLE='true')


class Exchange(TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.root = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        age = os.getenv('AXIOM_TEST_AGE_DIR')
        self.real_age = bool(age)
        stack.enter_context(patch.dict(os.environ, ENV, RUNNER_TEMP=str(self.root), clear=True))
        if age:
            generator = Path(age) / 'age-keygen'
            key = subprocess.check_output([generator, '-pq=false'], stderr=subprocess.DEVNULL)
            os.environ['AXIOM_RECIPIENT'] = subprocess.check_output([generator, '-y'], input=key).decode().strip()
            os.environ['AXIOM_SEALED_IDENTITY'] = key.decode().splitlines()[-1]
            stack.enter_context(patch.object(x, 'install', return_value=Path(age) / 'age'))
        else:
            stack.enter_context(patch.object(x, 'install', return_value=None))
            stack.enter_context(patch.object(x, 'verify_recipient'))
            stack.enter_context(patch.object(x, 'transform', lambda _, src, dst, *args: shutil.copyfile(src, dst)))
        self.recipient = os.environ['AXIOM_RECIPIENT']
        os.environ['AXIOM_EXPECTED_RECIPIENT'] = self.recipient
        self.archives = {}
        self.meta = {}
        stack.enter_context(patch.object(x, 'request', side_effect=self.request))

    def request(self, host, path, dest=None, token=None):
        self.assertEqual(host, 'api.github.com')
        self.assertEqual(token, 'fixture')
        identifier = path.removeprefix(x.API).split('/')[0]
        if dest:
            dest.write_bytes(self.archives[identifier])
        else:
            return self.meta[identifier]

    def upload(self, role):
        folder = self.root / ('sealed-' + RUN)
        stream = io.BytesIO()
        direct = (folder/'approved').is_dir()
        with zipfile.ZipFile(stream, 'w') as archive:
            if direct:
                for path in (folder/'approved').iterdir():
                    archive.write(path, path.name)
            else:
                archive.write(folder / 'sealed.age', 'sealed.age')
        shutil.rmtree(folder)
        raw = stream.getvalue()
        if self.real_age and not direct:
            self.assertNotIn(b'confidential fixture', raw)
        identifier = str(len(self.archives) + 1)
        sha = hashlib.sha256(raw).hexdigest()
        self.archives[identifier] = raw
        self.meta[identifier] = dict(id=int(identifier), name=f'axiom-{RUN}-1-{role}', expired=False,
                                     size_in_bytes=len(raw), digest='sha256:' + sha,
                                     workflow_run=dict(id=int(RUN), repository_id=1306396623,
                                                       head_repository_id=1306396623, head_sha=SHA))
        return identifier + ':' + sha

    def packet(self, role, names):
        for n in names:
            (self.root / n).write_bytes(b'confidential fixture:' + n.encode())
        files = {n:x.digest(self.root / n) for n in names}
        x.seal(role, files, self.root)
        return files, self.upload(role)

    @patch.object(delivery, 'release_plan', return_value={'unsignedWindows'})
    def test_native_without_optional_rn(self, _):
        receipts, ids = {}, {}
        self.assertEqual(set(delivery.delivery_roles()), {'windows', 'web', 'apple'})
        for role, names in delivery.delivery_roles().items():
            files, ids[role] = self.packet(role, names)
            receipts[role] = dict(delivery.identity(), role=role, digests=files)
        receipts['windows']['authenticode'] = 'verified'
        os.environ['ARTIFACTS'] = json.dumps(ids)
        for bad in (dict(receipts, winrn={}), {k: v for k, v in receipts.items() if k != 'apple'}):
            with self.assertRaisesRegex(ValueError, 'Incomplete'):
                delivery.combine(bad, self.root / 'wrong')
        with self.assertRaisesRegex(ValueError, 'Unrequested'):
            delivery.record('winrn')

        def manifests(folder, *_):
            self.assertEqual(len(list(folder.iterdir())), 9)
            for n in ('SHA256SUMS', 'release.json'):
                (folder / n).write_bytes(b'fixture')
        with patch.object(delivery, 'verify_release', side_effect=manifests):
            output = delivery.combine(receipts, self.root / 'assembled')
        os.environ['METADATA'] = self.upload('metadata')
        del os.environ['AXIOM_RECIPIENT']
        shutil.rmtree(delivery.stage_path())
        delivery.unpack_delivery(output, self.root / 'delivery')
        self.assertEqual(len(output['files']), 11)
        self.assertFalse(any('react-native' in name for name in output['files']))

    @patch.object(delivery, 'release_plan', return_value={'unsignedWindows', 'mcp'})
    def test_cross_machine_exchange_13_files(self, _):
        self.check_native_exchange(13)

    @patch.object(delivery, 'release_plan', return_value={'unsignedWindows'})
    def test_cross_machine_exchange_12_files_without_mcp(self, _):
        self.check_native_exchange(12)

    def check_native_exchange(self, total):
        receipts, ids = {}, {}
        for role, names in delivery.delivery_roles().items():
            files, ids[role] = self.packet(role, names)
            receipts[role] = dict(delivery.identity(), role=role, digests=files)
        from tools.release.web_first import restore, ARCHIVE
        browser = self.root / 'web-first'
        restore(dict(digests=receipts['web']['digests'], packet=ids['web']), browser)
        self.assertEqual(list(browser.iterdir()), [browser / ARCHIVE])
        self.assertEqual(x.digest(browser / ARCHIVE), receipts['web']['digests'][ARCHIVE])
        os.environ['ARTIFACTS'] = json.dumps(ids)
        for role in ('windows',):
            for status in (None, 'not-performed'):
                receipts[role]['authenticode'] = status
                with self.assertRaisesRegex(ValueError, 'Authenticode receipt'):
                    delivery.combine(receipts, self.root / 'wrong')
            receipts[role]['authenticode'] = 'verified'

        # Protocol is sealed separately. A receipt from the other MCP plan must fail.
        web = receipts['web']['digests'].copy()
        self.assertEqual(delivery.MCP_ARCHIVE in web, total == 13)
        if delivery.MCP_ARCHIVE in web:
            del web[delivery.MCP_ARCHIVE]
        else:
            web[delivery.MCP_ARCHIVE] = 'b'*64
        with patch.dict(receipts['web'], digests=web), self.assertRaisesRegex(ValueError, 'package receipt'):
            delivery.combine(receipts, self.root / 'wrong')

        def manifests(folder, *_):
            self.assertEqual(len(list(folder.iterdir())), total - 3)
            for n in ('SHA256SUMS', 'release.json'):
                (folder / n).write_bytes(b'confidential fixture:' + n.encode())

        with patch.object(delivery, 'verify_release', side_effect=manifests):
            output = delivery.combine(receipts, self.root / 'assembled')
        os.environ['METADATA'] = self.upload('metadata')
        del os.environ['AXIOM_RECIPIENT']
        shutil.rmtree(delivery.stage_path())
        delivery.unpack_delivery(output, self.root / 'delivery')
        self.assertEqual(len(output['files']) + 1, total)
        for name, sha in output['files'].items():
            self.assertEqual(x.digest(self.root / 'delivery' / name), sha)
        os.environ['AXIOM_RECIPIENT'] = self.recipient
        packet = self.packet('protocol', ['candidate.tgz'])
        if 'AXIOM_SEALED_IDENTITY' in os.environ:
            with patch.dict(os.environ, AXIOM_EXPECTED_RECIPIENT='age1'+'b'*58), self.assertRaises(ValueError):
                x.restore({'protocol': packet}, self.root)
        for target in ('web-first/protocol-artifact', 'proof', 'publish'):
            folder = self.root / target
            folder.mkdir()
            x.restore({'protocol': packet}, folder)
            self.assertEqual(x.digest(folder / 'candidate.tgz'), packet[0]['candidate.tgz'])

    def test_swap_expiry_wrong_id_and_ciphertext(self):
        files, ref = self.packet('protocol', ['candidate.tgz'])
        entry = dict(protocol=(files, ref))
        for changes in [dict(expired=True), dict(id=999), dict(name='other'), dict(digest='0'*64),
                        dict(workflow_run=dict(self.meta['1']['workflow_run'], head_sha='b'*40))]:
            with patch.dict(self.meta['1'], changes), self.assertRaises(ValueError):
                x.restore(entry, self.root)
        with self.assertRaises(ValueError):
            x.restore({'protocol': ({'candidate.tgz': '0'*64}, ref)}, self.root)
        for changes in [dict(GITHUB_RUN_ATTEMPT='2'), dict(GITHUB_REF_PROTECTED='false'),
                        dict(GITHUB_RUN_NUMBER='124'), dict(GITHUB_EVENT_NAME='pull_request'),
                        dict(RUNNER_ENVIRONMENT='self-hosted'), dict(GITHUB_REPOSITORY_ID='42')]:
            with patch.dict(os.environ, changes), self.assertRaises(ValueError):
                x.restore(entry, self.root)
        self.archives['1'] += b'changed'
        with self.assertRaises(ValueError):
            x.restore(entry, self.root)

    def test_redirect_is_single_hop_tls_and_drops_authentication(self):
        dest = self.root / 'out'
        with patch.object(x, 'request') as request, self.assertRaises(ValueError):
            x.download('github.com', '/public', dest, 'fixture')
        request.assert_not_called()
        location = 'https://productionresults123.blob.core.windows.net/a?sig=fixture'
        with patch.object(x, 'request', side_effect=[location, None]) as request:
            x.download('api.github.com', '/id/zip', dest, 'fixture')
            self.assertEqual(len(request.call_args.args), 3)
            self.assertFalse(request.call_args.kwargs)
        for bad in (location.replace('https:', 'http:'), location.replace('production', 'user@production'),
                    location.replace('.net/', '.net.invalid/'), 'https://example.org/x', location.split('?')[0]):
            with patch.object(x, 'request', return_value=bad) as request, self.assertRaises(ValueError):
                x.download('api.github.com', '/id/zip', dest)
            self.assertEqual(request.call_count, 1)
        with patch.object(x, 'request', return_value=location), self.assertRaises(ValueError):
            x.download('api.github.com', '/id/zip', dest)

    def test_public_assets_are_an_exact_set_with_verified_bytes(self):
        names = [n for group in delivery.ROLES.values() for n in group if n.endswith('.zip')]
        names += ['release.json', 'SHA256SUMS']
        for n in names:
            (self.root / n).write_bytes(n.encode())
        assets = [dict(name=n, size=len(n), state='uploaded', digest='sha256:'+x.digest(self.root/n)) for n in names]
        draft = dict(draft=True, assets=assets, tag_name='v2.10.12')
        delivery.verify_draft(draft, self.root, 'v2.10.12')
        for change in (dict(draft=False),dict(tag_name='other'),dict(assets=assets[:-1]),
                       dict(assets=assets+[dict(name='candidate.tgz')]),
                       dict(assets=[dict(assets[0], digest='changed')]+assets[1:])):
            with self.assertRaises(ValueError):
                delivery.verify_draft(draft | change, self.root, 'v2.10.12')

    def test_no_desktop_role_or_self_hosted_decryption(self):
        with self.assertRaises(ValueError):
            x.binding('desktop', {'request.zip': '0'*64})
        with patch.dict(os.environ, RUNNER_ENVIRONMENT='self-hosted'), self.assertRaises(ValueError):
            x.restore({}, self.root)

    @patch.object(delivery, 'release_plan', return_value={'unsignedWindows'})
    def test_legacy_waiver_cannot_authorize_a_hosted_build(self, _):
        payload = self.root / 'axiom.dll'
        payload.write_bytes(b'existing bytes')
        with patch.dict(os.environ, RUNNER_OS='Windows', GITHUB_JOB='build-windows', DELIVER='true'):
            with self.assertRaises(ValueError):
                delivery.sign_windows('windows', payload)
            with self.assertRaises(ValueError):
                delivery.verify_windows_payloads('windows', {})

    def test_manual_relay_only_restores_this_signed_pair(self):
        from tools.release import candidate
        os.environ.update(GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_JOB='build-windows')
        files, packet = self.packet('windows', delivery.ROLES['windows'])
        item = dict(delivery.identity(), role='windows', digests=files, authenticode='verified',
                    contract=candidate.contract('windows'), graphs={'windows': 'a'*64})
        os.environ.update(GITHUB_JOB='windows-relay', WINDOWS_RECEIPT=json.dumps(item), WINDOWS_PACKET=packet)
        uploads = {}
        def put(method, path, kind):
            self.assertEqual((method, kind), ('PUT', 'delivery'))
            uploads[path.name] = x.digest(path)
        with patch('tools.release.portable_delivery.current', side_effect=put):
            delivery.relay()
            self.assertEqual(uploads, files)
            uploads.clear()
            for change in [dict(run='1'), dict(authenticode='not-performed'), dict(buildNumber=0),
                           dict(digests=dict.fromkeys(files, 'b'*64)), dict(revision='f'*40)]:
                with patch.dict(os.environ, WINDOWS_RECEIPT=json.dumps(item | change)), self.assertRaises(ValueError):
                    delivery.relay()
            self.assertFalse(uploads)

    def test_isolated_guard_entry_ignores_poisoned_cwd_and_pythonpath(self):
        poison = self.root / 'poison'
        (poison / 'tools' / 'release').mkdir(parents=True)
        (poison / 'tools' / '__init__.py').write_text('')
        (poison / 'tools' / 'release' / '__init__.py').write_text('')
        (poison / 'tools' / 'release' / 'exchange.py').write_text(
            'raise AssertionError("poisoned workspace module imported")\n')
        (poison / 'tools' / 'release' / 'consumer_package.py').write_text(
            'raise AssertionError("poisoned consumer_package imported")\n')
        env = dict(PATH=os.environ.get('PATH', ''), PYTHONPATH=str(poison))
        result = subprocess.run(
            [os.sys.executable, '-I', '-B', str(delivery.REPO / 'tools/release/local_delivery.py'), 'relay-apple'],
            cwd=poison, env=env, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn('No module named', result.stderr)
        self.assertNotIn('poisoned', result.stderr)
        self.assertIn('KeyError', result.stderr)

    def test_manual_apple_sealed_upload_and_linux_relay_verify_all_zips_before_write(self):
        from tools.release import candidate
        from tools.release.consumer_package import package_native
        from tools.release.tests import test_consumer_package

        tree = 'c' * 40
        build = delivery.read_identity(delivery.REPO)
        with patch.object(test_consumer_package, 'REVISION', SHA):
            test_consumer_package.rn_package_fixtures(self.root / 'native-src', build['version'], int(ENV['GITHUB_RUN_NUMBER']))
        stage_dir = self.root / ('axiom-delivery-' + RUN)
        package_native(self.root / 'native-src', stage_dir, delivery.REPO, SHA)
        files = {name: x.digest(stage_dir / name) for name in sorted(delivery.ROLES['apple'])}
        graphs = dict.fromkeys(candidate.NATIVE, 'e' * 64)
        receipt = dict(delivery.identity(), role='apple', digests=files,
                       contract=candidate.contract('apple'), graphs=graphs)
        mac_env = dict(ENV, RUNNER_TEMP=str(self.root), GITHUB_EVENT_NAME='workflow_dispatch',
                       GITHUB_REF='refs/heads/main', GITHUB_ACTOR='luckievan', GITHUB_ACTOR_ID='136231429',
                       GITHUB_TRIGGERING_ACTOR='luckievan', GITHUB_WORKFLOW_SHA=SHA, CONTROL_SHA=SHA,
                       GITHUB_WORKFLOW_REF=x.REPO + '/.github/workflows/sdk-preview-release.yml@refs/heads/main',
                       GITHUB_JOB='native', RUNNER_ENVIRONMENT='self-hosted', RUNNER_OS='macOS',
                       RUNNER_ARCH='ARM64', RUNNER_NAME='mac-ci-arm64-03-Gin',
                       AXIOM_RELEASE_MAC_ID='666', AXIOM_MAC_SCOPE='03', AXIOM_MANUAL_REVIEW=SHA,
                       AXIOM_NATIVE_TREE=tree, AXIOM_RECIPIENT=self.recipient, DELIVER='true', PORTABLE='true')

        # Refuse manual upload if recipient is missing (no plaintext upload) or store token is present.
        for bad_mac in (dict(AXIOM_RECIPIENT=''), dict(AXIOM_STORE_TOKEN='leaked'),
                        dict(GITHUB_REF_PROTECTED='false'), dict(AXIOM_NATIVE_TREE='')):
            res = subprocess.run(
                [os.sys.executable, '-I', '-B', str(delivery.REPO / 'tools/release/local_delivery.py'), 'upload'],
                cwd=delivery.REPO,
                env=mac_env | bad_mac | {'RECEIPT': json.dumps(receipt), 'PATH': os.environ.get('PATH', '')},
                capture_output=True, text=True)
            self.assertNotEqual(res.returncode, 0, bad_mac)
            self.assertFalse((self.root / ('sealed-' + RUN) / 'sealed.age').exists())

        # Seal on local Mac using reviewed exchange.seal (produces sealed.age, never manual-apple.tar).
        with patch.dict(os.environ, mac_env, clear=True), \
                patch.object(x.subprocess, 'check_output', return_value=tree + '\n'):
            x.seal('apple', files, stage_dir)
        sealed_dir = self.root / ('sealed-' + RUN)
        self.assertTrue((sealed_dir / 'sealed.age').is_file())
        self.assertFalse((sealed_dir / 'manual-apple.tar').exists())
        packet_ref = self.upload('apple')
        artifact_id = packet_ref.split(':')[0]

        job_03 = dict(name='sdk / native-sdk / native (apple)', run_id=int(RUN), run_attempt=1,
                      head_sha=SHA, status='completed', conclusion='success',
                      runner_id=666, runner_name='mac-ci-arm64-03-Gin',
                      runner_group_id=1, runner_group_name='Default',
                      labels=['self-hosted', 'macOS', 'ARM64', 'mac-ci-arm64-03'])
        job_hosted = dict(name='sdk / native-sdk / native (apple)', run_id=int(RUN), run_attempt=1,
                          head_sha=SHA, status='completed', conclusion='success',
                          runner_id=999, runner_name='GitHub Actions 1',
                          runner_group_id=2, runner_group_name='GitHub Actions',
                          labels=['macos-15'])
        active_job = [job_03]

        def relay_request(host, path, dest=None, token=None):
            if path.endswith('/jobs?per_page=100'):
                return dict(total_count=len(active_job), jobs=list(active_job))
            return self.request(host, path, dest, token)

        linux_env = dict(ENV, RUNNER_TEMP=str(self.root), GITHUB_EVENT_NAME='workflow_dispatch',
                         GITHUB_REF='refs/heads/main',
                         GITHUB_WORKFLOW_REF=x.REPO + '/.github/workflows/sdk-preview-release.yml@refs/heads/main',
                         GITHUB_JOB='apple-relay', RUNNER_ENVIRONMENT='github-hosted',
                         RUNNER_OS='Linux', RUNNER_ARCH='X64',
                         AXIOM_EXPECTED_RECIPIENT=self.recipient,
                         AXIOM_SEALED_IDENTITY=os.environ.get('AXIOM_SEALED_IDENTITY', ''),
                         APPLE_PACKET=packet_ref, APPLE_RECEIPT=json.dumps(receipt),
                         APPLE_TARGET='03', EXPECTED_TREE=tree)
        uploads = {}

        def put(method, path, kind):
            self.assertEqual((method, kind), ('PUT', 'delivery'))
            uploads[path.name] = x.digest(path)

        with patch.dict(os.environ, linux_env, clear=True), \
                patch.object(x, 'request', side_effect=relay_request), \
                patch('tools.release.portable_delivery.current', side_effect=put):
            delivery.relay_apple()
            self.assertEqual(uploads, files)
            # Hosted Apple producer must also pass full tree + protected checks with zero exemption.
            uploads.clear()
            active_job[:] = [job_hosted]
            with patch.dict(os.environ, linux_env | {'APPLE_TARGET': 'hosted'}, clear=True):
                delivery.relay_apple()
                self.assertEqual(uploads, files)
                uploads.clear()
                for hosted_bad in (dict(GITHUB_REF_PROTECTED='false'), dict(EXPECTED_TREE=''),
                                   dict(EXPECTED_TREE='d' * 40), dict(GITHUB_REF='refs/heads/feature')):
                    with patch.dict(os.environ, linux_env | {'APPLE_TARGET': 'hosted'} | hosted_bad, clear=True), \
                            self.assertRaises(ValueError):
                        delivery.relay_apple()
            # Negative cases on local 03 target: wrong platform, job, tree, target, receipt, job status, expiry.
            active_job[:] = [job_03]
            for bad_env in (dict(RUNNER_ENVIRONMENT='self-hosted'), dict(RUNNER_OS='macOS'),
                            dict(GITHUB_JOB='verify-release'), dict(EXPECTED_TREE='d' * 40),
                            dict(APPLE_TARGET='02'), dict(APPLE_TARGET='hosted'),
                            dict(APPLE_PACKET=artifact_id + ':' + '0' * 64), dict(GITHUB_REF_PROTECTED='false'),
                            dict(APPLE_RECEIPT=json.dumps(receipt | {'revision': 'f' * 40})),
                            dict(APPLE_RECEIPT=json.dumps(receipt | {'contract': {}}))):
                with patch.dict(os.environ, linux_env | bad_env, clear=True), self.assertRaises(ValueError):
                    delivery.relay_apple()
            job_03['conclusion'] = 'failure'
            with self.assertRaises(ValueError):
                delivery.relay_apple()
            job_03['conclusion'] = 'success'
            active_job[:] = [job_03, job_03]
            with self.assertRaises(ValueError):
                delivery.relay_apple()
            active_job[:] = [job_03]
            self.meta[artifact_id]['expired'] = True
            with self.assertRaises(ValueError):
                delivery.relay_apple()
            self.meta[artifact_id]['expired'] = False
            self.assertFalse(uploads)

        # Tamper the 4th archive (alphabetically last: axiom-sdk-macos.zip) with an extra unmanifested file
        # and verify ZERO files are written (all 4 ZIPs must pass full manifest+digest checks before any PUT).
        tampered_dir = self.root / 'tampered'
        tampered_dir.mkdir()
        for name in sorted(delivery.ROLES['apple']):
            shutil.copyfile(stage_dir / name, tampered_dir / name)
        with zipfile.ZipFile(tampered_dir / 'axiom-sdk-macos.zip', 'a') as z:
            z.writestr('include/evil.h', b'extra')
        tampered_files = {name: x.digest(tampered_dir / name) for name in sorted(delivery.ROLES['apple'])}
        tampered_receipt = receipt | {'digests': tampered_files}
        with patch.dict(os.environ, mac_env, clear=True), \
                patch.object(x.subprocess, 'check_output', return_value=tree + '\n'):
            x.seal('apple', tampered_files, tampered_dir)
        tampered_packet = self.upload('apple')
        uploads.clear()
        with patch.dict(os.environ, linux_env | {'APPLE_PACKET': tampered_packet,
                                                 'APPLE_RECEIPT': json.dumps(tampered_receipt)}, clear=True), \
                patch.object(x, 'request', side_effect=relay_request), \
                patch('tools.release.portable_delivery.current', side_effect=put):
            with self.assertRaisesRegex(ValueError, 'manifest file set mismatch'):
                delivery.relay_apple()
            self.assertFalse(uploads)

        # Also tamper a member's content inside the 4th archive without changing its file list
        # and verify member hash mismatch rejects before any PUT.
        bad_hash_dir = self.root / 'bad-hash'
        bad_hash_dir.mkdir()
        for name in sorted(delivery.ROLES['apple']):
            shutil.copyfile(stage_dir / name, bad_hash_dir / name)
        with zipfile.ZipFile(stage_dir / 'axiom-sdk-macos.zip', 'r') as src, \
                zipfile.ZipFile(bad_hash_dir / 'axiom-sdk-macos.zip', 'w') as dst:
            for item in src.infolist():
                data = src.read(item.filename)
                if item.filename != 'manifest.json':
                    data = data + b'tampered'
                dst.writestr(item.filename, data)
        bad_hash_files = {name: x.digest(bad_hash_dir / name) for name in sorted(delivery.ROLES['apple'])}
        bad_hash_receipt = receipt | {'digests': bad_hash_files}
        with patch.dict(os.environ, mac_env, clear=True), \
                patch.object(x.subprocess, 'check_output', return_value=tree + '\n'):
            x.seal('apple', bad_hash_files, bad_hash_dir)
        bad_hash_packet = self.upload('apple')
        uploads.clear()
        with patch.dict(os.environ, linux_env | {'APPLE_PACKET': bad_hash_packet,
                                                 'APPLE_RECEIPT': json.dumps(bad_hash_receipt)}, clear=True), \
                patch.object(x, 'request', side_effect=relay_request), \
                patch('tools.release.portable_delivery.current', side_effect=put):
            with self.assertRaisesRegex(ValueError, 'member hash mismatch'):
                delivery.relay_apple()
            self.assertFalse(uploads)

    def test_only_dedicated_windows_signing_context(self):
        payload = self.root / 'axiom.dll'
        payload.touch()
        env = {k:str(self.root) for k in ('SystemRoot','TEMP','TMP','USERPROFILE','APPDATA','LOCALAPPDATA')}
        other = 'refs/tags/v2.10.2'
        with patch.dict(os.environ, env, GITHUB_REF=other,
                        GITHUB_WORKFLOW_REF=ENV['GITHUB_WORKFLOW_REF'].replace(TAG, other),
                        RUNNER_ENVIRONMENT='self-hosted', RUNNER_OS='Windows',
                        RUNNER_NAME='windows-ci-02', RUNNER_ARCH='X64', AXIOM_RUN_SIGNER_DIGEST='a'*64), \
                patch.object(subprocess, 'run') as sign:
            delivery.sign_windows('windows', payload)
            self.assertIn('Set-AuthenticodeSignature', sign.call_args.args[0][-1])
            self.assertNotIn('GH_TOKEN', sign.call_args.kwargs['env'])
            with self.assertRaises(ValueError):
                delivery.sign_windows('winrn', payload)
            for change in [dict(GITHUB_RUN_ATTEMPT='2'), dict(GITHUB_REF_PROTECTED='false'),
                           dict(AXIOM_RUN_SIGNER_DIGEST=''), dict(GITHUB_EVENT_NAME='pull_request')]:
                with patch.dict(os.environ, change), self.assertRaises(ValueError):
                    delivery.sign_windows('windows', payload)
            sign.assert_called_once()


class HandoffPair(TestCase):
    def test_only_the_signed_recipient_can_unlock_a_job(self):
        binary = Path('isolated/age')
        recipient = 'age1'+'c'*58
        with patch.dict(os.environ, AXIOM_EXPECTED_RECIPIENT=recipient,
                        AXIOM_SEALED_IDENTITY='AGE-SECRET-KEY-1'+'A'*58, clear=True), \
                patch.object(x.subprocess, 'check_output', return_value=recipient.encode()+b'\n') as derive:
            x.verify_recipient(binary)
            self.assertEqual(derive.call_args.args[0], [binary.with_name('age-keygen'), '-y'])
            self.assertEqual(derive.call_args.kwargs['env'], {})
            derive.return_value = ('age1'+'d'*58).encode()
            with self.assertRaises(ValueError):
                x.verify_recipient(binary)
            os.environ['AXIOM_SEALED_IDENTITY'] = ''
            with self.assertRaises(ValueError):
                x.verify_recipient(binary)


class SignedReceipt(TestCase):
    def test_only_one_protected_push_for_the_signed_candidate(self):
        tag = 'v' + receipt.registry.coordinates()[receipt.registry.WEB]
        run = dict(id=int(RUN), head_branch=tag, head_sha=SHA, path=receipt.ENTRY, run_attempt=1,
                   event='push', actor=dict(login='test'), triggering_actor=dict(login='test'),
                   created_at='2026-12-25T08:00:00Z')
        ref = dict(object=dict(type='tag',sha='e'*40))
        obj = dict(tag=tag,sha='e'*40,object=dict(type='commit',sha=SHA),
                   message='signed',tagger=dict(date=run['created_at']))
        env = dict(ENV, GITHUB_ACTOR='test', GITHUB_REF_NAME=tag, GITHUB_REF='refs/tags/'+tag,
                   SIGNER='test', TOOL_PIN='fixture')
        def execute(source, count, job):
            with patch.object(receipt,'api',side_effect=[ref,source,dict(total_count=count,workflow_runs=[job])]), \
                    patch.object(receipt,'verify',return_value='ok'):
                return receipt.verify_push(env)
        self.assertEqual(execute(obj,1,run),'ok')
        for source,count,job in [(obj,2,run),(obj,1,dict(run,run_attempt=2)),
                (dict(obj,object=dict(type='commit',sha='d'*40)),1,run),
                (obj,1,dict(run,id=1)),(obj,1,dict(run,triggering_actor=dict(login='other')))]:
            with self.assertRaises(ValueError):
                execute(source,count,job)

    def test_pre_tag_policy_and_isolation_on_the_checked_workflows(self):
        import re
        # Historical protected-slot contract remains pinned to its actual release.
        target = 'v2.12.2'
        suffix = target[1:].replace('.', '')
        execute = (delivery.REPO / '.github/workflows/sdk-execute.yml').read_text()
        wrapper = (delivery.REPO / '.github/workflows/sdk-preview-release.yml').read_text()
        slot, = re.findall(r'^      (AXIOM_XFER_' + suffix + r'_[0-9A-F]{32}):$', execute, re.M)
        old, = re.findall(r'secrets\.(AXIOM_XFER_21012_[A-F0-9]{32})', execute.split('\n  recover-246:\n')[1])
        self.assertCountEqual(re.findall(r'^      (AXIOM_XFER_\w+):$', execute, re.M), [slot, old])
        self.assertIn('      ' + old + ':\n        required: false\n', execute)
        self.assertNotIn('secrets.' + old, execute.split('\n  recover-246:\n')[0])
        self.assertNotIn("recover-241:", execute)
        self.assertNotIn("publish-rn-npm:", execute)
        public = Path(self.enterContext(tempfile.TemporaryDirectory())) / 'fixture.pub'
        public.write_text('ssh-ed25519 public comment')
        def entries(field, rows):
            return dict(total_count=len(rows), **{field: rows})
        paths = {'collaborators/luckievan/permission': dict(permission='admin'),
                 'git/matching-refs/tags/' + target: [], 'git/matching-refs/heads/' + target: [],
                 'releases?per_page=100': [], 'actions/runs?branch=' + target: dict(total_count=0),
                 'actions/secrets?per_page=100': entries('secrets', [dict(name=k) for k in
                    ('AXIOM_NPM_TOKEN', 'WECOM_ROBOTS_KEY')]),
                 'actions/organization-secrets?per_page=100': entries('secrets', []),
                 'rulesets?includes_parents=true&per_page=100': [
                    dict(target='tag', enforcement='active', source=x.REPO, id=i) for i in (1, 2)]}
        for entry in ('sdk-preview-release', 'rn-sdk-release'):
            paths[f'actions/workflows/{entry}.yml/runs?per_page=100'] = dict(workflow_runs=[])
        for i in (1, 2):
            paths[f'rulesets/{i}'] = dict(conditions=dict(ref_name=dict(include=['refs/tags/' + target], exclude=[])),
                bypass_actors=[dict(actor_type='RepositoryRole', actor_id=5, bypass_mode='always')] if i == 1 else [],
                rules=[dict(type=k) for k in (['creation'] if i == 1 else ['update', 'deletion'])])
        for role, keys in {'release':[slot], 'verify':[slot], 'transfer':[]}.items():
            env = 'axiom-' + role + '-' + suffix
            path = 'environments/' + env
            paths[path] = dict(name=env, can_admins_bypass=False, protection_rules=[dict(type='branch_policy')],
                               deployment_branch_policy=dict(protected_branches=False, custom_branch_policies=True))
            paths[path + '/deployment-branch-policies?per_page=100'] = entries('branch_policies',
                                                                            [dict(name=target, type='tag')])
            paths[path + '/secrets?per_page=100'] = entries('secrets', [dict(name=k) for k in keys])
        variables = dict(AXIOM_REGISTRY_SIGNER='ssh-ed25519 public', AXIOM_RELEASE_MAC_POLICY='hosted',
                         AXIOM_RELEASE_MAC_TARGETS='hosted', AXIOM_REGISTRY_TOOL_SHA256=receipt.tool_digest())
        paths['environments/axiom-release-' + suffix + '/variables?per_page=100'] = entries(
            'variables', [dict(name=k, value=v) for k, v in variables.items()])
        def check():
            receipt.check_controls('luckievan', ENV['AXIOM_RECIPIENT'], public)
        legacy_packages = {receipt.registry.WEB: '2.12.2', receipt.registry.PROTOCOL: '2.12.2'}
        with patch.object(receipt, 'api', side_effect=paths.__getitem__), \
                patch.object(receipt.registry, 'coordinates', return_value=legacy_packages):
            check()
            key = 'environments/axiom-release-' + suffix + '/variables?per_page=100'
            for mode, targets in [('02','02'),('03','03'),('local-first','02,03'),('03','02')]:
                selected = dict(variables, AXIOM_RELEASE_MAC_POLICY=mode, AXIOM_RELEASE_MAC_TARGETS=targets)
                with patch.dict(paths, {key: entries('variables', [dict(name=k, value=v) for k,v in selected.items()])}):
                    if mode == '03' and targets == '02':
                        with self.assertRaises(ValueError):
                            check()
                    else:
                        check()
            for name, value in [('rulesets/2', dict(bypass_actors=[{}])),
                                ('actions/runs?branch=' + target, dict(total_count=1)),
                                ('actions/organization-secrets?per_page=100', entries('secrets', [dict(name=slot)])),
                                (path + '/secrets?per_page=100', entries('secrets', [dict(name=slot)])),
                                ('environments/axiom-verify-' + suffix + '/secrets?per_page=100',
                                 entries('secrets', [dict(name="AXIOM_XFER_2108_" + "A"*32)])),
                                ('environments/axiom-release-' + suffix + '/secrets?per_page=100',
                                 entries('secrets', [dict(name=slot), dict(name="AXIOM_XFER_2108_" + "A"*32)])),
                                (path, dict(can_admins_bypass=True)),
                                (path + '/deployment-branch-policies?per_page=100',
                                 entries('branch_policies', [dict(name=target, type='branch')]))]:
                with patch.dict(paths[name], value), self.assertRaises(ValueError):
                    check()
            with self.assertRaises(ValueError):
                receipt.check_controls('luckievan', '', public)
            public.write_text('ssh-ed25519 changed')
            with self.assertRaises(ValueError):
                check()

    def test_real_ed25519_signature_and_binding(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, HOME=tmp, SSH_AUTH_SOCK=''):
            key = Path(tmp) / 'fixture'
            subprocess.run(['ssh-keygen', '-q', '-t', 'ed25519', '-N', '', '-f', key], check=True)
            pub = key.with_suffix('.pub')
            signer = ' '.join(pub.read_text().split()[:2])
            version = receipt.registry.coordinates()
            first = ','.join(n + '@' + version[n] for n in [receipt.registry.PROTOCOL,receipt.registry.MCP] if n in version)
            body = receipt.payload(SHA, 'e'*40, 'd'*40, 25, 'operator', ENV['AXIOM_RECIPIENT'], first, 100)
            signature = subprocess.check_output(['ssh-keygen', '-Y', 'sign', '-f', key, '-n', receipt.DOMAIN],
                                                input=body, stderr=subprocess.DEVNULL)
            def encode(data):
                return receipt.base64.b64encode(data).decode()
            def message(data):
                return '.'.join([receipt.DOMAIN, encode(data), encode(signature)])
            args = dict(message=message(body), signer=signer, pin=receipt.tool_digest(), sha=SHA,
                        actor='operator', tag='v'+version[receipt.registry.WEB], created=111, tagged=105)
            with patch.object(receipt, 'tested', return_value='e'*40):
                self.assertEqual(receipt.verify(**args)['first'], first)
                for changes in (dict(tagged=99), dict(created=4000), dict(pin='a'*64), dict(sha='c'*40),
                                dict(actor='another'), dict(tag='v1.0.0'), dict(message=message(body+b' '))):
                    with self.assertRaises((ValueError,subprocess.CalledProcessError)):
                        receipt.verify(**(args | changes))
            with patch.object(receipt, 'tested', return_value='f'*40), self.assertRaises(ValueError):
                receipt.verify(**args)
