import hashlib
import importlib.util
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release import reuse_msvc

ROOT = Path(__file__).resolve().parents[3]


class LockedTools(unittest.TestCase):
    def test_msvc_registration_and_activation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            self.assertIsNone(reuse_msvc.environment(root))
            vc = root / 'VC'
            tools = vc / 'Tools/MSVC/14.51.12345/bin/Hostx64/x64'
            tools.mkdir(parents=True)
            for name in ['cl.exe', 'link.exe']:
                (tools / name).touch()
            env = dict(VCTOOLSVERSION='14.51.12345', PATH=str(tools))
            with patch.object(reuse_msvc.shutil, 'which', side_effect=lambda name, path: str(Path(path) / name)), \
                    patch.object(reuse_msvc.subprocess, 'run') as compile_probe:
                compile_probe.return_value.returncode = 0
                self.assertTrue(reuse_msvc.usable(vc, env))
                self.assertFalse(reuse_msvc.usable(vc, dict(env, PATH=str(root))))
                self.assertFalse(reuse_msvc.usable(vc, dict(env, VCTOOLSVERSION='14.50.12345')))
                compile_probe.return_value.returncode = 1
                self.assertFalse(reuse_msvc.usable(vc, env))

    def test_verified_wheel_reuse_and_recovery(self):
        spec = importlib.util.spec_from_file_location('wheels', ROOT / '.github/routing/locked-wheels.py')
        wheels = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(wheels)
        with tempfile.TemporaryDirectory() as tmp, patch.object(wheels, 'download', return_value=b'good') as fetch:
            args = (Path(tmp), 'https://example.invalid/test.whl', hashlib.sha256(b'good').hexdigest(), 4)
            wheel = wheels.resolve(*args)
            self.assertEqual(wheels.resolve(*args), wheel)
            self.assertEqual(fetch.call_count, 1)
            wheel.write_bytes(b'evil')
            self.assertEqual(wheels.resolve(*args).read_bytes(), b'good')
            self.assertEqual(fetch.call_count, 2)
            wheel.unlink()
            fetch.return_value = b'evil'
            with self.assertRaisesRegex(ValueError, 'digest'):
                wheels.resolve(*args)
            self.assertFalse(wheel.exists())

    def test_locked_hosted_windows_producer(self):
        text = (ROOT / '.github/workflows/sdk-execute.yml').read_text()
        build = text.split('\n  build:\n', 1)[1].split('\n  react-native:', 1)[0]
        for step in ('github-hosted/Windows/X64', 'windows-tools.ps1', '--semantic --target windows-x64-msvc-static',
                     'windows-x64-d3d12 --variant release', 'build_preview.py --platform windows',
                     'WINDOWS_PROOF=out/b/windows-consumers.json', 'tools.release.local_delivery windows'):
            self.assertIn(step, build)
        self.assertNotIn('desktop_packet', text)
