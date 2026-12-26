"""Exercise NTFS boundaries against a verified Windows W5 installation in a fresh directory."""
import argparse
import base64
import ctypes as c
import json
import os
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch


class WindowsStoreTest(unittest.TestCase):
    def setUp(self):
        self.path = root / self._testMethodName
        self.path.mkdir(mode=0o700)
        self.directory = str(self.path)
        self.identity = self.invoke('identify')['result']

    def invoke(self, op, name=None, data=b'chunk'):
        request = {'directory': self.directory, 'identity': getattr(self, 'identity', None),
                   'op': op, 'name': name, 'bytes': base64.b64encode(data).decode()}
        p = subprocess.run([sys.executable, '-I', '-B', '-S', '-X', 'utf8', helper],
                           input=json.dumps(request).encode(), capture_output=True, timeout=15)
        answer = json.loads(p.stdout)
        self.assertEqual(p.stderr, b'')
        self.assertEqual(p.returncode, int('error' in answer))
        return answer

    def test_publish(self):
        name = '工程 🟩.axiom'
        before = self.invoke('create', name)['result']['sha256']
        self.assertEqual(self.invoke('create', name, b'other')['error'], 'PROJECT_FILE_EXISTS')
        self.assertEqual(self.invoke('read', name)['result']['sha256'], before)
        self.assertEqual((self.path / name).read_bytes(), b'chunk')
        self.assertEqual(len(list(self.path.iterdir())), 1)

    def test_names(self):
        for name in ('..\\a.axiom', 'a:b.axiom', 'AUX.axiom', 'COM1.axiom', 'ALIAS~1.axiom',
                     'input.axiom.', 'x.axiom:stream.axiom'):
            self.assertEqual(self.invoke('create', name)['error'], 'PROJECT_NAME_INVALID')
        self.assertEqual(list(self.path.iterdir()), [])

    def test_directory_replaced(self):
        other = self.path.with_suffix('.original')
        self.path.rename(other)
        self.path.mkdir(mode=0o700)
        self.assertEqual(self.invoke('create', 'a.axiom')['error'], 'PROJECT_DIRECTORY_CHANGED')
        self.assertFalse(list(self.path.iterdir()) or list(other.iterdir()))

    def test_reparse(self):
        junction = self.path.with_suffix('.junction')
        subprocess.run(['node', '-e', "require('fs').symlinkSync(process.argv[1],process.argv[2],'junction')",
                        self.directory, str(junction)], check=True)
        try:
            self.directory = str(junction)
            self.assertIn('error', self.invoke('identify'))
            self.assertIn('error', self.invoke('create', 'file.axiom'))
            self.assertFalse(list(self.path.iterdir()))
        finally:
            junction.rmdir()

    def test_file_shape(self):
        first = self.path / 'first.axiom'
        first.write_bytes(b'original')
        os.link(first, self.path / 'second.axiom')
        self.assertIn('error', self.invoke('read', first.name))
        (self.path / 'second.axiom').unlink()
        self.assertIn('error', self.invoke('read', 'FIRST.axiom'))
        self.assertEqual(first.read_bytes(), b'original')
        with (self.path / 'large.axiom').open('xb') as f:
            f.truncate(32 * 1024 * 1024 + 1)
        self.assertIn('error', self.invoke('read', 'large.axiom'))

    def test_private_files(self):
        store = win.Store(self.directory)
        try:
            self.assertIsNone(store.read_store())
            store.write_store({'status': 'pending'})
            digest = store.write_managed(b'first', None, 32)
            with self.assertRaisesRegex(ValueError, 'MANAGED_ALREADY_EXISTS'):
                store.write_managed(b'second', None, 32)
            with self.assertRaisesRegex(ValueError, 'MANAGED_SOURCE_CHANGED'):
                store.write_managed(b'second', 'sha256:' + '0' * 64, 32)
            self.assertEqual(store.read_managed(32)[0], b'first')
            store.write_managed(b'second', digest, 32)
            checkpoint = self.path / 'checkpoint.json'
            checkpoint.write_bytes(b'{"replacement":true}')
            with self.assertRaises(ValueError):
                store.write_store({'status': 'clean'})
            self.assertEqual(checkpoint.read_bytes(), b'{"replacement":true}')
        finally:
            store.close()
        os.link(self.path / '.owner.lock', self.path / 'alias')
        with self.assertRaises(ValueError):
            win.Store(self.directory)

    def test_nonprivate_store_rejected_before_lock(self):
        # Construct an empty synthetic directory with one extra allow ACE
        # for local Users (read attributes only). Never change a store ACL.
        class Attributes(c.Structure):
            _fields_ = [('size', win.D), ('descriptor', win.P), ('inherit', win.D)]

        convert = win.bind(win.security.ConvertStringSecurityDescriptorToSecurityDescriptorW,
                           win.w.BOOL, win.w.LPCWSTR, win.D, win.P, win.P)
        create = win.bind(win.io.kernel.CreateDirectoryW, win.w.BOOL, win.w.LPCWSTR, win.P)
        descriptor = win.P()
        child = self.path / 'nonprivate'
        win.check(convert('D:P(A;OICI;FA;;;OW)(A;;0x80;;;BU)', 1, c.byref(descriptor), None))
        try:
            attributes = Attributes(c.sizeof(Attributes), descriptor, 0)
            win.check(create(str(child), c.byref(attributes)))
        finally:
            win.free(descriptor)
        with self.assertRaisesRegex(ValueError, 'PRIVATE_ACCESS_REQUIRED'):
            win.Store(str(child))
        self.assertEqual(list(child.iterdir()), [])

    def test_flush_outcomes(self):
        request = {'op':'create', 'directory':self.directory, 'identity':self.identity,
                   'name':'test.axiom', 'bytes':'YWJj'}
        # No production hooks. Simulate a failed file flush before publish and
        # a failed directory flush after exactly one successful rename.
        with patch.object(win.io, 'flush', return_value=False):
            with self.assertRaises(OSError):
                win.project(request, lambda _: True, 32)
        self.assertEqual(list(self.path.iterdir()), [])
        real = win.io.flush
        with patch.object(win.io, 'flush', side_effect=lambda h: False if win.io.identity(h) == self.identity else real(h)):
            with self.assertRaisesRegex(ValueError, 'PROJECT_PUBLISH_OUTCOME_UNKNOWN'):
                win.project(request, lambda _: True, 32)
        self.assertEqual((self.path / 'test.axiom').read_bytes(), b'abc')
        self.assertEqual(len(list(self.path.iterdir())), 1)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('installed', type=Path)
    parser.add_argument('new_output', type=Path)
    args = parser.parse_args()
    if sys.platform != 'win32':
        parser.error('Windows required')
    root = args.new_output.absolute()
    root.mkdir(mode=0o700)
    helper = args.installed.resolve(strict=True) / 'sdk/native/node/project-files.py'
    sys.path.insert(0, str(helper.parent))
    import windows_store as win
    unittest.main(argv=[sys.argv[0]], verbosity=2)
