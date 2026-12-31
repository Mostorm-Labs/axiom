"""Exercise the downloader, local cache and hosted installation boundary without a network or keys."""
from contextlib import ExitStack
import hashlib
import io
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from tools.release import age_tool as tool, exchange
from tools.release.tests.test_exchange import ENV, SHA, RUN


class PinnedAge(unittest.TestCase):
    location = b'https://release-assets.githubusercontent.com/asset?sig=private-fixture'

    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.tmp = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        runner = self.tmp / '_temp'
        runner.mkdir()
        stack.enter_context(patch.dict(os.environ, tool.clean_env() | dict(
            RUNNER_ENVIRONMENT='github-hosted', RUNNER_TEMP=str(runner)), clear=True))
        stack.enter_context(patch.object(tool.platform, 'system', return_value='Windows'))
        stack.enter_context(patch.object(tool.platform, 'machine', return_value='AMD64'))
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, 'w') as z:
            for name in ('age', 'age-keygen'):
                z.writestr('age/' + name + '.exe', name.encode())
        self.good = buf.getvalue()
        pin = ('windows-amd64.zip', len(self.good), hashlib.sha256(self.good).hexdigest())
        stack.enter_context(patch.dict(tool.PINS, {('Windows', 'amd64'): pin}))
        self.directory = tool.cache_root()
        self.dest = self.directory / (pin[2] + '-' + pin[0])
        self.responses = []
        self.calls = []
        stack.enter_context(patch.object(tool.subprocess, 'run', side_effect=self.simulate))
        stack.enter_context(patch.object(tool.time, 'sleep'))

    def simulate(self, args, **kwargs):
        self.assertEqual(kwargs['env'], tool.clean_env())
        if args[-1] == '--version':
            self.assertEqual(args[0].read_bytes(), args[0].stem.encode())
            return subprocess.CompletedProcess(args, 0, b'v1.4.0\r\n')
        self.assertEqual(args[1], '-q')
        self.assertEqual(args[args.index('--proto')+1], '=https')
        self.assertFalse({'-L', '--location', '-k', '--insecure'} & set(args))
        self.assertNotIn('private-fixture', str(args))
        self.assertLessEqual(kwargs['timeout'], 75)
        url = kwargs['input']
        self.calls.append(url)
        if url.startswith(b'url = "https://github.com/'):
            return subprocess.CompletedProcess(args, 0, b'302\n' + self.location)
        self.assertEqual(url, b'url = "' + self.location + b'"\n')
        code, status, data = self.responses.pop(0)
        out = Path(args[args.index('--output')+1])
        self.assertFalse(out.exists())
        out.write_bytes(data)
        return subprocess.CompletedProcess(args, code, status + b'\n', b'private-fixture')

    def producer_env(self, windows=False):
        env = dict(ENV, GITHUB_ACTOR='luckievan', GITHUB_ACTOR_ID='136231429',
                   GITHUB_TRIGGERING_ACTOR='luckievan', GITHUB_WORKFLOW_SHA=SHA,
                   CONTROL_SHA=SHA, RUNNER_ENVIRONMENT='self-hosted', DELIVER='true',
                   RUNNER_TEMP=os.environ['RUNNER_TEMP'])
        env.pop('GH_TOKEN')
        if windows:
            env.update(GITHUB_JOB='build-windows', RUNNER_OS='Windows', RUNNER_ARCH='X64',
                       RUNNER_NAME='windows-ci-01', WINDOWS_RECIPIENT='age1' + 'a'*58,
                       CI01_ADMITTED=RUN+'/'+SHA, PARENT_RUN=RUN, MANUAL_RELEASE='false')
        else:
            env.update(GITHUB_JOB='native', RUNNER_OS='macOS', RUNNER_ARCH='ARM64',
                       RUNNER_NAME='mac-ci-arm64-03-Gin', AXIOM_RELEASE_MAC_ID='666',
                       AXIOM_MAC_SCOPE='03')
        return env

    def test_self_hosted_apple_and_windows_cold_then_offline(self):
        windows_archive = self.good
        for windows in (False, True):
            with self.subTest(windows=windows), patch.dict(os.environ, self.producer_env(windows), clear=True):
                system, machine = ('Windows', 'amd64') if windows else ('Darwin', 'arm64')
                if windows:
                    self.good = windows_archive
                else:
                    buf = io.BytesIO()
                    with tarfile.open(fileobj=buf, mode='w:gz') as tar:
                        for name in ('age', 'age-keygen'):
                            data = name.encode()
                            info = tarfile.TarInfo('age/' + name)
                            info.size = len(data)
                            tar.addfile(info, io.BytesIO(data))
                    self.good = buf.getvalue()
                pin = ('fixture.zip' if windows else 'fixture.tar.gz', len(self.good),
                       hashlib.sha256(self.good).hexdigest())
                with patch.object(tool.platform, 'system', return_value=system), \
                        patch.object(tool.platform, 'machine', return_value=machine), \
                        patch.dict(tool.PINS, {(system, machine): pin}):
                    root = tool.cache_root()
                    self.assertFalse(root.parent.exists())
                    self.responses = [(0, b'200', self.good)]
                    tool.stage('prepare')
                    tool.stage('offline')
                    self.assertEqual(root.stat().st_mode & 0o777, 0o700)
                    self.assertEqual(root.parent.stat().st_mode & 0o777, 0o700)
                    self.assertEqual(len(list(root.iterdir())), 1)
                    self.assertEqual(len(self.calls), 2)
                    import shutil
                    shutil.rmtree(root.parent)
                    self.calls.clear()
        self.good = windows_archive

    def test_self_hosted_existing_directories_and_unsafe_boundaries(self):
        with patch.dict(os.environ, self.producer_env(), clear=True):
            root = tool.cache_root()
            root.parent.mkdir(mode=0o700)
            root.mkdir(mode=0o700)
            self.responses = [(0, b'200', self.good)]
            self.assertEqual(tool.archive(True), self.good)
            self.assertEqual(tool.archive(), self.good)
            root.chmod(0o777)
            with self.assertRaisesRegex(ValueError, 'unsafe.*permissions'):
                tool.archive()
            root.chmod(0o700)
            root.parent.chmod(0o777)
            with self.assertRaisesRegex(ValueError, 'unsafe.*permissions'):
                tool.archive()
            root.parent.chmod(0o700)
            with patch.object(tool.os, 'geteuid', return_value=os.geteuid()+1):
                with self.assertRaisesRegex(ValueError, 'unsafe.*ownership'):
                    tool.archive()

    def test_self_hosted_rejects_links_traversal_and_wrong_source(self):
        with patch.dict(os.environ, self.producer_env(), clear=True):
            root = tool.cache_root()
            target = self.tmp / 'target'
            target.mkdir(mode=0o700)
            root.parent.symlink_to(target, target_is_directory=True)
            with self.assertRaisesRegex(ValueError, 'unsafe'):
                tool.archive(True)
            self.assertEqual(list(target.iterdir()), [])
            root.parent.unlink()
            root.parent.mkdir(mode=0o700)
            root.symlink_to(target, target_is_directory=True)
            with self.assertRaisesRegex(ValueError, 'unsafe'):
                tool.archive(True)
            self.assertEqual(list(target.iterdir()), [])
            with patch.dict(os.environ, RUNNER_TEMP=str(self.tmp / 'x' / '..' / '_temp')):
                with self.assertRaisesRegex(ValueError, 'invalid runner temp'):
                    tool.archive(True)
            with patch.dict(os.environ, GITHUB_RUN_ID='../escape'):
                with self.assertRaisesRegex(ValueError, 'unexpected age runner'):
                    tool.archive(True)
            self.assertFalse(self.calls)

    def test_windows_acl_check_is_fail_closed_and_scrubs_environment(self):
        root = self.tmp / 'safe'
        root.mkdir(mode=0o700)
        with patch.object(tool, 'windows_host', return_value=True), \
                patch.dict(os.environ, {'SystemRoot': str(self.tmp), 'GH_TOKEN': 'secret'}), \
                patch.object(tool.subprocess, 'run') as run:
            run.return_value.returncode = 0
            tool.check_directory(root)
            args, kwargs = run.call_args
            self.assertIn('-NonInteractive', args[0])
            self.assertEqual(kwargs['env']['AXIOM_AGE_CACHE_DIRECTORY'], str(root))
            self.assertNotIn('GH_TOKEN', kwargs['env'])
            run.return_value.returncode = 1
            with self.assertRaisesRegex(ValueError, 'unsafe.*ACL'):
                tool.check_directory(root)
            run.side_effect = subprocess.TimeoutExpired('powershell', 15)
            with self.assertRaisesRegex(ValueError, 'cannot verify.*ACL'):
                tool.check_directory(root)

    def test_windows_creation_is_bounded_and_scrubs_environment(self):
        target = self.tmp / 'new'
        with patch.object(tool, 'windows_host', return_value=True), \
                patch.dict(os.environ, {'SystemRoot': str(self.tmp), 'GH_TOKEN': 'secret'}), \
                patch.object(tool.subprocess, 'run') as run:
            run.return_value.returncode = 0
            tool.create_directory(target)
            args, kwargs = run.call_args
            self.assertIn(tool.WINDOWS_DIRECTORY_CREATE, args[0])
            self.assertNotIn('GH_TOKEN', kwargs['env'])
            run.return_value.returncode = 1
            with self.assertRaisesRegex(ValueError, 'cannot create'):
                tool.create_directory(target)

    def test_self_hosted_diagnostics_name_only_the_checked_layer(self):
        with patch.dict(os.environ, self.producer_env(), clear=True):
            root = tool.cache_root()
            for index, stage in enumerate(('runner-temp', 'run', 'cache')):
                calls = []
                def check(path):
                    calls.append(path)
                    if len(calls) == index + 1:
                        raise ValueError('secret/path fixture')
                with self.subTest(stage=stage), patch.object(tool, 'check_directory', side_effect=check):
                    with self.assertRaises(ValueError) as failure:
                        tool.cache_directories(root, True)
                    self.assertEqual(str(failure.exception), 'cannot verify age cache directory (' + stage + ')')

    def test_cold_then_offline(self):
        self.responses = [(0, b'200', self.good)]
        tool.stage('prepare')
        self.assertEqual(self.dest.read_bytes(), self.good)
        tool.stage('prepare')
        self.dest.unlink()
        with self.assertRaisesRegex(ValueError, 'missing offline'):
            tool.stage('offline')
        self.assertEqual(len(self.calls), 2)

    def test_warm_replacement_rejected_before_identity(self):
        self.directory.mkdir()
        with patch.object(exchange, 'verify_recipient') as recipient, patch.dict(os.environ, RUNNER_OS='Linux', RUNNER_ARCH='X64', GITHUB_JOB='publish', GITHUB_EVENT_NAME='push'):
            for data in [b'partial', b'!' * len(self.good)]:
                self.dest.write_bytes(data)
                with self.assertRaisesRegex(ValueError, 'mismatch'):
                    tool.stage('prepare')
                with self.assertRaisesRegex(ValueError, 'mismatch'):
                    exchange.restore({}, self.tmp)
                self.assertEqual(self.dest.read_bytes(), data)
            recipient.assert_not_called()
        self.assertFalse(self.calls)

    def test_hosted_installs_recheck_bytes_even_after_successful_staging(self):
        self.responses = [(0, b'200', self.good)]
        tool.stage('prepare')
        tool.stage('offline')
        (tool.cache_root() / self.dest.name).write_bytes(b'!' * len(self.good))
        with self.assertRaisesRegex(ValueError, 'digest mismatch'):
            exchange.install(self.tmp)
        self.assertFalse((self.tmp / 'age.exe').exists())
        self.assertEqual(len(self.calls), 2)

    def test_no_following_link_or_using_untrusted_runner(self):
        self.directory.mkdir()
        source = self.tmp / 'other'
        source.write_bytes(self.good)
        os.link(source, self.dest)
        with self.assertRaisesRegex(ValueError, 'unsafe'):
            tool.stage('prepare')
        with patch.dict(os.environ, RUNNER_ENVIRONMENT='self-hosted'), self.assertRaisesRegex(ValueError, 'runner'):
            tool.stage('prepare')
        for key in ('AXIOM_SEALED_IDENTITY', 'GH_TOKEN', 'NODE_AUTH_TOKEN'):
            with patch.dict(os.environ, {key: 'fixture'}), self.assertRaisesRegex(ValueError, 'isolated'):
                tool.stage('prepare')
        self.assertFalse(self.calls)

    def test_short_read_and_reset_reacquire_signed_hop_then_commit_once(self):
        self.responses = [(0, b'200', b'short'), (56, b'200', b'partial'), (0, b'200', self.good)]
        tool.stage('prepare')
        self.assertEqual(len(self.calls), 6)
        self.assertEqual(list(self.directory.iterdir()), [self.dest])
        self.assertEqual(self.dest.read_bytes(), self.good)

    def test_only_transient_get_is_retried_and_failures_are_redacted(self):
        for code, status, data, expected, attempts in [
            (0, b'503', b'', 'HTTP 503', 3), (0, b'403', b'', 'HTTP 403', 1),
            (0, b'302', b'', 'HTTP 302', 1), (18, b'200', b'', 'interrupted', 3),
            (28, b'000', b'', 'timeout', 3), (23, b'200', b'', 'disk write', 1),
            (60, b'000', b'', 'TLS', 1), (63, b'200', b'', 'oversize', 1),
            (0, b'200', b'!' * len(self.good), 'digest mismatch', 1),
        ]:
            with self.subTest(code=code, status=status):
                self.responses = [(code, status, data)] * attempts
                self.calls.clear()
                with self.assertRaisesRegex(ValueError, expected) as exc:
                    tool.stage('prepare')
                self.assertNotIn('private-fixture', str(exc.exception))
                self.assertEqual(len(self.calls), attempts * 2)
                self.assertEqual(list(self.directory.iterdir()), [])

    def test_deadline_covers_both_hops_and_stops_retries(self):
        with patch.object(tool.time, 'monotonic', side_effect=[0, 1, 181, 181]), \
                self.assertRaisesRegex(ValueError, 'deadline'):
            tool.stage('prepare')
        self.assertEqual(len(self.calls), 1)
        with patch.object(tool.subprocess, 'run', side_effect=subprocess.TimeoutExpired('private-fixture', 1)) as run, \
                self.assertRaisesRegex(ValueError, '^release timeout$'):
            tool.stage('prepare')
        self.assertEqual(run.call_count, 3)
        self.assertFalse(self.dest.exists())

    def test_signed_https_only_and_no_config_injection(self):
        good = self.location
        for url in (good.replace(b'https:', b'http:'), good.replace(b'.com/', b'.com.evil/'),
                    good.replace(b'://', b'://user@'), good.split(b'?')[0], good+b'#extra',
                    good+b'"\noutput=bad', good+b'\\'):
            self.location = url
            with self.assertRaisesRegex(ValueError, '^untrusted release redirect$'):
                tool.stage('prepare')
        self.assertFalse(self.dest.exists())

    def test_cannot_overwrite_a_concurrent_cache_entry(self):
        self.responses = [(0, b'200', self.good)]

        def race(_, dest):
            dest.write_bytes(b'foreign')
            raise FileExistsError

        with patch.object(tool.os, 'link', race), self.assertRaisesRegex(ValueError, 'length mismatch'):
            tool.stage('prepare')
        self.assertEqual(self.dest.read_bytes(), b'foreign')
