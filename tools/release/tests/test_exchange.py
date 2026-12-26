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

from tools.release import desktop_packet, exchange as x, local_delivery as delivery, registry_receipt as receipt

RUN = '4321'
SHA = 'a' * 40
TAG = 'refs/tags/v2.10.5'
ENV = dict(GITHUB_REPOSITORY=x.REPO, GITHUB_REPOSITORY_ID='1306396623', GITHUB_RUN_ID=RUN,
           GITHUB_SHA=SHA, GITHUB_RUN_NUMBER='123', GITHUB_RUN_ATTEMPT='1', GITHUB_REF=TAG,
           GITHUB_REF_PROTECTED='true', GITHUB_EVENT_NAME='push',
           GITHUB_WORKFLOW_REF=x.REPO + '/.github/workflows/sdk-preview-release.yml@' + TAG,
           RUNNER_OS='macOS', RUNNER_ENVIRONMENT='github-hosted', AXIOM_BUILD_NUMBER='123',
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
        with zipfile.ZipFile(stream, 'w') as archive:
            archive.write(folder / 'sealed.age', 'sealed.age')
        shutil.rmtree(folder)
        raw = stream.getvalue()
        if self.real_age:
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
        receipts, ids = {}, {'winrn': ''}
        self.assertEqual(set(delivery.delivery_roles()), {'windows', 'web', 'apple'})
        for role, names in delivery.delivery_roles().items():
            self.assertFalse(delivery.rn_names(role, delivery.read_identity(delivery.REPO)))
            files, ids[role] = self.packet(role, names)
            receipts[role] = dict(delivery.identity(), role=role, digests=files)
        receipts['windows']['authenticode'] = 'not-performed'
        os.environ['ARTIFACTS'] = json.dumps(ids)
        for bad in (dict(receipts, winrn={}), {k: v for k, v in receipts.items() if k != 'apple'}):
            with self.assertRaisesRegex(ValueError, 'Incomplete'):
                delivery.combine(bad, self.root / 'wrong')
        with self.assertRaisesRegex(ValueError, 'Unrequested'):
            delivery.record('winrn')

        def manifests(folder, *_):
            self.assertEqual(len(list(folder.iterdir())), 10)
            for n in ('SHA256SUMS', 'release.json'):
                (folder / n).write_bytes(b'fixture')
        with patch.object(delivery, 'verify_release', side_effect=manifests):
            output = delivery.combine(receipts, self.root / 'assembled')
        os.environ['METADATA'] = self.upload('metadata')
        del os.environ['AXIOM_RECIPIENT']
        shutil.rmtree(delivery.stage_path())
        delivery.unpack_delivery(output, self.root / 'delivery')
        self.assertEqual(len(output['files']), 12)
        self.assertFalse(any('react-native' in name for name in output['files']))

    @patch.object(delivery, 'release_plan', return_value={'reactNative', 'unsignedWindows'})
    def test_cross_machine_exchange_18_files(self, _):
        receipts, ids = {}, {}
        for role, names in delivery.ROLES.items():
            files, ids[role] = self.packet(role, names | delivery.rn_names(role, delivery.read_identity(delivery.REPO)).keys())
            receipts[role] = dict(delivery.identity(), role=role, digests=files)
        from tools.release.web_first import restore, ARCHIVE
        browser = self.root / 'web-first'
        restore(dict(digests=receipts['web']['digests'], packet=ids['web']), browser)
        self.assertEqual(list(browser.iterdir()), [browser / ARCHIVE])
        self.assertEqual(x.digest(browser / ARCHIVE), receipts['web']['digests'][ARCHIVE])
        os.environ['ARTIFACTS'] = json.dumps(ids)
        for role in ('windows', 'winrn'):
            for status in (None, 'verified'):
                receipts[role]['authenticode'] = status
                with self.assertRaisesRegex(ValueError, 'Authenticode receipt'):
                    delivery.combine(receipts, self.root / 'wrong')
            receipts[role]['authenticode'] = 'not-performed'

        def manifests(folder, *_):
            self.assertEqual(len(list(folder.iterdir())), 15)
            for n in ('SHA256SUMS', 'release.json'):
                (folder / n).write_bytes(b'confidential fixture:' + n.encode())

        with patch.object(delivery, 'verify_release', side_effect=manifests), patch.object(delivery, 'check_tarball'):
            output = delivery.combine(receipts, self.root / 'assembled')
        os.environ['METADATA'] = self.upload('metadata')
        del os.environ['AXIOM_RECIPIENT']
        shutil.rmtree(delivery.stage_path())
        delivery.unpack_delivery(output, self.root / 'delivery')
        self.assertEqual(len(output['files']), 17)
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
        draft = dict(draft=True, assets=assets, tag_name='v2.10.5')
        delivery.verify_draft(draft, self.root, 'v2.10.5')
        for change in (dict(draft=False),dict(tag_name='other'),dict(assets=assets[:-1]),
                       dict(assets=assets+[dict(name='candidate.tgz')]),
                       dict(assets=[dict(assets[0], digest='changed')]+assets[1:])):
            with self.assertRaises(ValueError):
                delivery.verify_draft(draft | change, self.root, 'v2.10.5')

    def test_isolated_hardware_request_and_wrong_identity_rejection(self):
        # Use a second real, temporary key when testing with the pinned age binary.
        desktop = 'age1'+'d'*58
        key = 'fixture'
        if self.real_age:
            generator = x.install(None).with_name('age-keygen')
            secret = subprocess.check_output([generator, '-pq=false'], stderr=subprocess.DEVNULL)
            desktop = subprocess.check_output([generator, '-y'], input=secret).decode().strip()
            key = secret.decode().splitlines()[-1]
        hosted = self.root/'hosted'
        hosted.mkdir()
        data = {'install/bin/axiom.dll': b'dll', 'adapter/axiom_windows_public_adapter_tests.exe': b'exe'}
        files = {}
        for name in delivery.ROLES['windows']:
            data['packages/'+name] = name.encode()
            files[name] = hashlib.sha256(name.encode()).hexdigest()
        request = dict(run=RUN, parent=RUN, attempt='1', revision=SHA, workflow=SHA,
                       build=delivery.read_identity(delivery.REPO)['displayVersion'],
                       dll=hashlib.sha256(b'dll').hexdigest(), adapter=hashlib.sha256(b'exe').hexdigest())
        with zipfile.ZipFile(hosted/'request.zip','x') as z:
            z.writestr('request.json', json.dumps(request))
            for name, content in data.items():
                z.writestr(name, content)
        def receipt():
            return json.dumps(dict(delivery.identity(), role='windows', digests=files, authenticode='not-performed'))

        env = dict(RUNNER_OS='Windows', RUNNER_ARCH='X64', RELEASE_RECIPIENT=self.recipient,
                   AXIOM_RECIPIENT=desktop, GITHUB_JOB='build-windows', WINDOWS_RECEIPT=receipt(), ROOT=str(hosted))
        out = io.StringIO()
        with patch.dict(os.environ, env):
            for change in [dict(GITHUB_RUN_ATTEMPT='2'), dict(GITHUB_RUN_ID='999'), dict(GITHUB_SHA='b'*40),
                           dict(RELEASE_RECIPIENT=desktop), dict(GITHUB_JOB='native'),
                           dict(RUNNER_ENVIRONMENT='self-hosted')]:
                with patch.dict(os.environ, change), self.assertRaises(ValueError):
                    desktop_packet.run('seal', out)
            with patch.dict(files, {'axiom-sdk-windows.zip': 'a'*64}):
                with patch.dict(os.environ, WINDOWS_RECEIPT=receipt()), self.assertRaises(ValueError):
                    desktop_packet.run('seal', out)
            desktop_packet.run('seal', out)
        proof = dict(row.split('=') for row in out.getvalue().splitlines())
        artifact = self.upload('desktop')
        target = self.root/'consumption'
        target.mkdir()
        env.update(ROOT=str(target), GITHUB_JOB='desktop-accept', RUNNER_NAME='windows-ci-02', RUNNER_ENVIRONMENT='self-hosted',
                   HOSTED_DLL=proof['dll'], PACKET_DIGEST=proof['packet'], DESKTOP_ARTIFACT=artifact,
                   AXIOM_EXPECTED_RECIPIENT=desktop)
        with patch.dict(os.environ, env):
            if self.real_age:
                with self.assertRaises(ValueError):  # release key cannot open the desktop packet
                    desktop_packet.run('receive', out)
            os.environ['AXIOM_SEALED_IDENTITY'] = key
            if self.real_age:
                self.assertEqual(desktop_packet.recipient(), desktop)
            for change in [dict(RUNNER_NAME='windows-ci-01'), dict(GITHUB_RUN_ATTEMPT='2'),
                           dict(GITHUB_RUN_ID='24'), dict(RELEASE_RECIPIENT=desktop),
                           dict(PACKET_DIGEST='a'*64),dict(GITHUB_SHA='b'*40),dict(GITHUB_JOB='publish')]:
                with patch.dict(os.environ, change), self.assertRaises(ValueError):
                    desktop_packet.run('receive', out)
            with self.assertRaises(ValueError):
                x.restore({'web': ({'request.zip':proof['packet']}, artifact)}, target)
            with patch.dict(self.archives, {'1':self.archives['1']+b'!'}), self.assertRaises(ValueError):
                desktop_packet.run('receive', out)
            desktop_packet.run('receive', out)
            self.assertEqual(x.digest(target/'request.zip'), proof['packet'])
            self.assertEqual(json.loads((target/'packet/request.json').read_text()), request)
            with patch.dict(os.environ, HOSTED_DLL='0'*64):
                os.remove(target/'request.zip')
                with self.assertRaises(ValueError):
                    desktop_packet.run('receive', out)

    def test_preserve_binaries_and_report_no_authenticode_only_for_this_release(self):
        env = dict(RUNNER_ENVIRONMENT='github-hosted', RUNNER_OS='Windows', RUNNER_ARCH='X64',
                   DELIVER='true', ROOT=str(self.root), GITHUB_OUTPUT=str(self.root/'outputs'),
                   GITHUB_STEP_SUMMARY=str(self.root/'summary'))
        payload = self.root / 'axiom.dll'
        payload.write_bytes(b'existing bytes')
        folder = self.root / 'packet/packages'
        folder.mkdir(parents=True)
        with zipfile.ZipFile(folder/'axiom-sdk-windows.zip', 'w') as z:
            z.writestr('bin/axiom.dll', payload.read_bytes())
        with zipfile.ZipFile(folder/'axiom-demo-windows.zip', 'w') as z:
            z.writestr('axiom.dll', payload.read_bytes())
            z.writestr('axiom_example.exe', b'demo')
        with patch.dict(os.environ, env, GITHUB_JOB='build-windows'), patch.object(subprocess, 'run') as cmd:
            self.assertFalse(delivery.sign_windows('windows', payload))
            with patch.dict(os.environ, WINDOWS_SIGNER_SHA256='a'*64):
                self.assertFalse(delivery.sign_windows('windows', payload))
            self.assertEqual(payload.read_bytes(), b'existing bytes')
            delivery.record('windows')
            record = json.loads((self.root/'outputs').read_text().split('=', 1)[1])
            self.assertEqual(record['authenticode'], 'not-performed')
            self.assertIn('not performed', (self.root/'summary').read_text())
            for change in [dict(GITHUB_EVENT_NAME='pull_request'), dict(GITHUB_REF_PROTECTED='false'),
                           dict(GITHUB_RUN_ATTEMPT='2'), dict(DELIVER='false'), dict(PORTABLE='false'),
                           dict(GITHUB_WORKFLOW_REF='other'), dict(GITHUB_JOB='native'),
                           dict(RUNNER_ENVIRONMENT='self-hosted', RUNNER_NAME='windows-ci-02'),
                           dict(AXIOM_RECIPIENT=''), dict(GITHUB_REPOSITORY_ID='1'), dict(AXIOM_BUILD_NUMBER='1')]:
                with patch.dict(os.environ, change), self.assertRaises(ValueError):
                    delivery.sign_windows('windows', payload)
            with patch.dict(os.environ, GITHUB_JOB='native'):
                self.assertFalse(delivery.sign_windows('winrn', payload))
                path = self.root / 'rn.tgz'
                for content in (b'rn', b''):
                    with tarfile.open(path, 'w:gz') as t:
                        member = tarfile.TarInfo('package/native/windows/bin/axiom.dll')
                        member.size = len(content)
                        t.addfile(member, io.BytesIO(content))
                    if content:
                        self.assertEqual(delivery.verify_windows_payloads('winrn', {path.name:path}), 'not-performed')
                    else:
                        with self.assertRaises(ValueError):
                            delivery.verify_windows_payloads('winrn', {path.name:path})
            cmd.assert_not_called()

    def test_only_dedicated_windows_signing_context(self):
        payload = self.root / 'axiom.dll'
        payload.touch()
        env = {k:str(self.root) for k in ('SystemRoot','TEMP','TMP','USERPROFILE','APPDATA','LOCALAPPDATA')}
        other = 'refs/tags/v2.10.2'
        with patch.dict(os.environ, env, GITHUB_REF=other,
                        GITHUB_WORKFLOW_REF=ENV['GITHUB_WORKFLOW_REF'].replace(TAG, other),
                        RUNNER_ENVIRONMENT='self-hosted', RUNNER_OS='Windows',
                        RUNNER_NAME='windows-ci-02', RUNNER_ARCH='X64', WINDOWS_SIGNER_SHA256='a'*64), \
                patch.object(subprocess, 'run') as sign:
            delivery.sign_windows('windows', payload)
            self.assertIn('Set-AuthenticodeSignature', sign.call_args.args[0][-1])
            self.assertNotIn('GH_TOKEN', sign.call_args.kwargs['env'])
            with self.assertRaises(ValueError):
                delivery.sign_windows('winrn', payload)
            for change in [dict(GITHUB_RUN_ATTEMPT='2'), dict(GITHUB_REF_PROTECTED='false'),
                           dict(WINDOWS_SIGNER_SHA256=''), dict(GITHUB_EVENT_NAME='pull_request')]:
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
        target = 'v' + delivery.read_identity(delivery.REPO)['version']
        suffix = target[1:].replace('.', '')
        execute = (delivery.REPO / '.github/workflows/sdk-execute.yml').read_text()
        slot, = re.findall(r'^      (AXIOM_XFER_\w+):$', execute, re.M)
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
        for role, keys in {'release':[slot], 'verify':[slot], 'desktop':['AXIOM_DESKTOP_' + suffix], 'transfer':[]}.items():
            env = 'axiom-' + role + '-' + suffix
            path = 'environments/' + env
            paths[path] = dict(name=env, can_admins_bypass=False, protection_rules=[dict(type='branch_policy')],
                               deployment_branch_policy=dict(protected_branches=False, custom_branch_policies=True))
            paths[path + '/deployment-branch-policies?per_page=100'] = entries('branch_policies',
                                                                            [dict(name=target, type='tag')])
            paths[path + '/secrets?per_page=100'] = entries('secrets', [dict(name=k) for k in keys])
        variables = dict(AXIOM_REGISTRY_SIGNER='ssh-ed25519 public', AXIOM_RELEASE_MAC_POLICY='hosted',
                         AXIOM_RELEASE_MAC_TARGETS='hosted', AXIOM_REGISTRY_TOOL_SHA256=receipt.tool_digest(),
                         AXIOM_DESKTOP_RECIPIENT='age1' + 'd'*58)
        paths['environments/axiom-release-' + suffix + '/variables?per_page=100'] = entries(
            'variables', [dict(name=k, value=v) for k, v in variables.items()])
        def check():
            receipt.check_controls('luckievan', ENV['AXIOM_RECIPIENT'], public)
        with patch.object(receipt, 'api', side_effect=paths.__getitem__):
            check()
            for name, value in [('rulesets/2', dict(bypass_actors=[{}])),
                                ('actions/runs?branch=' + target, dict(total_count=1)),
                                ('actions/organization-secrets?per_page=100', entries('secrets', [dict(name=slot)])),
                                (path + '/secrets?per_page=100', entries('secrets', [dict(name=slot)])),
                                (path, dict(can_admins_bypass=True)),
                                (path + '/deployment-branch-policies?per_page=100',
                                 entries('branch_policies', [dict(name=target, type='branch')]))]:
                with patch.dict(paths[name], value), self.assertRaises(ValueError):
                    check()
            with self.assertRaises(ValueError):
                receipt.check_controls('luckievan', variables['AXIOM_DESKTOP_RECIPIENT'], public)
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
            first = ','.join(n + '@' + version[n] for n in [receipt.registry.PROTOCOL,receipt.registry.MCP])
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
