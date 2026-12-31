from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import hashlib
import os
import subprocess

from tools.release import exchange, local_delivery, windows_age_library as lib, windows_private


class WindowsAgeLibrary(unittest.TestCase):
    def test_library_subprocess_does_not_inherit_read_token(self):
        with patch.dict('os.environ', {'GH_TOKEN': 'synthetic', 'NODE_AUTH_TOKEN': 'synthetic'}), \
                patch.object(exchange.subprocess, 'run') as run:
            exchange.encrypt_windows(Path('source'), Path('dest'), 'recipient')
            args, kwargs = run.call_args
            self.assertIn('-I', args[0])
            self.assertNotIn('GH_TOKEN', kwargs['env'])
            self.assertNotIn('NODE_AUTH_TOKEN', kwargs['env'])
            self.assertTrue(kwargs['check'])

    def test_exclusive_output_and_failed_encryption_cleanup(self):
        class Recipient:
            @staticmethod
            def from_str(value):
                if value != 'test-recipient':
                    raise ValueError('invalid recipient')
                return value

        def encrypt(inp, out, recipients):
            self.assertEqual(recipients, ['test-recipient'])
            out.write(inp.read())

        module = SimpleNamespace(x25519=SimpleNamespace(Recipient=Recipient), encrypt_io=encrypt)
        with TemporaryDirectory() as temp, patch.object(lib, 'library', return_value=module):
            root = Path(temp)
            source, target = root / 'source', root / 'packet'
            source.write_bytes(b'fixture')
            with self.assertRaises(ValueError):
                lib.encrypt(source, target, 'invalid')
            self.assertFalse(target.exists())
            lib.encrypt(source, target, 'test-recipient')
            self.assertEqual(target.read_bytes(), b'fixture')
            with self.assertRaises(FileExistsError):
                lib.encrypt(source, target, 'test-recipient')
            self.assertEqual(target.read_bytes(), b'fixture')
            target.unlink()
            def interrupted(inp, out, recipients):
                out.write(b'incomplete')
                raise OSError('fixture')
            module.encrypt_io = interrupted
            with self.assertRaises(OSError):
                lib.encrypt(source, target, 'test-recipient')
            self.assertFalse(target.exists())

    def test_library_rejects_changed_binary_before_import(self):
        with TemporaryDirectory() as temp, patch.object(lib.sys, 'prefix', temp):
            binary = Path(temp) / 'Lib/site-packages/pyrage/pyrage.pyd'
            binary.parent.mkdir(parents=True)
            binary.write_bytes(b'tampered')
            with patch.object(lib.importlib.util, 'spec_from_file_location') as load:
                with self.assertRaisesRegex(ValueError, 'digest mismatch'):
                    lib.library()
                load.assert_not_called()

    def test_atomic_copy_rejects_changes_and_preserves_existing_target(self):
        with TemporaryDirectory() as temp:
            root = Path(temp)
            source, target = root / 'source', root / 'final'
            source.write_bytes(b'fixture')
            digest = hashlib.sha256(b'fixture').hexdigest()
            with self.assertRaisesRegex(ValueError, 'changed'):
                local_delivery.save_windows(source, target, '0' * 64)
            self.assertEqual({p.name for p in root.iterdir()}, {'source'})
            local_delivery.save_windows(source, target, digest)
            self.assertEqual(target.read_bytes(), b'fixture')
            with self.assertRaises(FileExistsError):
                local_delivery.save_windows(source, target, digest)
            self.assertEqual(target.read_bytes(), b'fixture')
            self.assertEqual({p.name for p in root.iterdir()}, {'source', 'final'})

    def test_private_acl_command_does_not_receive_credentials(self):
        with TemporaryDirectory() as temp:
            root = Path(temp)
            with patch.dict('os.environ', {'SystemRoot': temp, 'GH_TOKEN': 'synthetic'}), \
                    patch.object(windows_private.subprocess, 'run') as run:
                run.return_value.returncode = 0
                windows_private.ensure(root)
                self.assertNotIn('GH_TOKEN', run.call_args.kwargs['env'])
                run.return_value.returncode = 1
                with self.assertRaisesRegex(ValueError, 'secure'):
                    windows_private.ensure(root)
                with self.assertRaisesRegex(ValueError, 'Invalid'):
                    windows_private.ensure(Path('relative') / 'handoff')

    def test_ci01_prepares_private_root_before_staging_tools(self):
        script = (Path(__file__).resolve().parents[3] / '.github/desktop/windows-tools.ps1').read_text()
        self.assertLess(script.index('windows-private.ps1'), script.index('locked-wheels.py'))
        self.assertLess(script.index('Stale Windows working directory'), script.index('windows-private.ps1'))

    @unittest.skipUnless(os.name == 'nt', 'Windows ACL fixture')
    def test_real_private_acl_refuses_untrusted_read_and_preserves_it(self):
        with TemporaryDirectory() as temp:
            parent = Path(temp) / 'owned'
            parent.mkdir()
            script = r'''
$p=$env:AXIOM_TEST_DIRECTORY
$u=[Security.Principal.WindowsIdentity]::GetCurrent().User
$a=New-Object Security.AccessControl.DirectorySecurity
$a.SetOwner($u); $a.SetAccessRuleProtection($true,$false)
foreach($sid in @($u.Value,'S-1-5-18','S-1-5-32-544')) {
 $s=New-Object Security.Principal.SecurityIdentifier($sid)
 $r=New-Object Security.AccessControl.FileSystemAccessRule($s,'FullControl','ContainerInherit,ObjectInherit','None','Allow')
 $a.AddAccessRule($r)
}
[IO.Directory]::SetAccessControl($p,$a)
'''
            env = dict(os.environ, AXIOM_TEST_DIRECTORY=str(parent))
            subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command', script], env=env, check=True)
            child = parent / 'handoff'
            windows_private.ensure(child)
            windows_private.ensure(child)
            script = r'''
$p=$env:AXIOM_TEST_DIRECTORY
$a=[IO.Directory]::GetAccessControl($p)
$s=New-Object Security.Principal.SecurityIdentifier('S-1-5-32-545')
$r=New-Object Security.AccessControl.FileSystemAccessRule($s,'Read','ContainerInherit,ObjectInherit','None','Allow')
$a.AddAccessRule($r); [IO.Directory]::SetAccessControl($p,$a)
'''
            env['AXIOM_TEST_DIRECTORY'] = str(child)
            subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command', script], env=env, check=True)
            for _ in range(2):
                with self.assertRaisesRegex(ValueError, 'secure'):
                    windows_private.ensure(child)
