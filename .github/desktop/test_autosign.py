"""Synthetic PE fixtures and an inert queue. No host tools or certificate stores."""
import hashlib
import os
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

import autosign


def image(dll):
    data = bytearray(512)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 60, 128)
    data[128:134] = b'PE\0\0\x64\x86'
    data[151] = 32 if dll else 0
    data[152:154] = b'\x0b\x02'
    return data


class Signing(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base = Path(tmp.name).resolve()
        self.root, self.repo = base/'sdk-7', base/'w7'
        self.inputs = (self.root/'packet/install/bin/axiom.dll', self.repo/'out/b/demo/axiom_example.exe')
        self.expected = {}
        for path in self.inputs:
            path.parent.mkdir(parents=True)
            path.write_bytes(image(path.suffix == '.dll'))
            self.expected[path.name] = hashlib.sha256(path.read_bytes()).hexdigest()
        self.stage = self.root/'autosign'
        self.outside = base/'other'
        self.outside.write_bytes(b'untouched')
        env = dict(GITHUB_RUN_ID='7', RUNNER_TEMP=str(base), GITHUB_WORKSPACE=str(base),
                   WINDOWS_SIGNER_SHA256='a'*64)
        for ctx in [patch.dict(os.environ, env, clear=True), patch.object(autosign, 'qualified', return_value=True)]:
            ctx.start()
            self.addCleanup(ctx.stop)

    def fake(self, stage):
        self.assertEqual(stage, self.stage)
        queue = stage/'private/all_files'
        queue.mkdir(parents=True)
        for src in self.inputs:
            data = bytearray((stage/src.name).read_bytes())
            struct.pack_into('<II', data, 296, 512, 8)
            (queue/src.name).write_bytes(data + b'fixture!')
        return queue

    def run_pair(self, tool, verify=lambda _: None):
        with patch('builtins.print'), patch.object(autosign, 'invoke', tool), patch.object(autosign, 'verify', verify):
            autosign.sign_pair(self.root, self.repo, self.expected)

    def test_valid_pair_and_cleanup(self):
        inspected = []
        self.run_pair(self.fake, lambda p: inspected.append(p.name))
        self.assertEqual(inspected, [p.name for p in self.inputs])
        self.assertTrue(all(p.read_bytes().endswith(b'fixture!') for p in self.inputs))
        self.assertFalse(self.stage.exists())
        self.assertEqual(self.outside.read_bytes(), b'untouched')

    def test_rejects_bad_queue_and_preserves_originals(self):
        for mode in ('unsupported', 'failure', 'substitute', 'extra', 'no-signature', 'verify'):
            def tool(stage):
                queue = self.fake(stage)
                if mode == 'failure':
                    raise RuntimeError('failed')
                if mode == 'unsupported':
                    (queue/'axiom.dll').unlink()
                if mode == 'extra':
                    (queue/'extra.exe').touch()
                if mode == 'no-signature':
                    (queue/'axiom.dll').write_bytes(image(True))
                if mode == 'substitute':
                    with (queue/'axiom_example.exe').open('r+b') as f:
                        f.seek(350)
                        f.write(b'x')

            def verify(path):
                if mode == 'verify' and path.name.endswith('.exe'):
                    raise RuntimeError('unverified')

            with self.subTest(mode=mode), self.assertRaises((ValueError, RuntimeError)):
                self.run_pair(tool, verify)
            self.assertFalse(self.stage.exists())
            self.assertEqual(self.outside.read_bytes(), b'untouched')
            for p in self.inputs:
                self.assertEqual(p.read_bytes(), image(p.suffix == '.dll'))

    def test_wrong_root_hash_and_stale_queue(self):
        def forbidden(stage):
            self.fail('tool invoked')
        with self.assertRaises(ValueError):
            autosign.sign_pair(self.repo, self.root, self.expected)
        self.expected['axiom.dll'] = '0'*64
        with self.assertRaises(ValueError):
            self.run_pair(forbidden)
        self.assertFalse(self.stage.exists())
        self.stage.mkdir()
        with self.assertRaises(FileExistsError):
            self.run_pair(forbidden)
        self.assertTrue(self.stage.exists())

    def test_duplicate_link_and_wrong_image(self):
        path = self.inputs[0]
        alias = self.repo/'link'
        alias.hardlink_to(path)
        with self.assertRaises(ValueError):
            self.run_pair(self.fake)
        alias.unlink()
        with self.assertRaises(ValueError):
            autosign.check_image(image(False), None, True)
        with self.assertRaises(ValueError):
            autosign.check_image(image(True), None, False)

    def test_verify_requires_embedded_signature_pin_and_timestamp(self):
        with patch.object(autosign, 'powershell') as ps:
            autosign.verify(self.inputs[0])
        script = ps.call_args.args[0][1]
        for token in ('Get-AuthenticodeSignature', 'TimeStamperCertificate', 'SignerCertificate.RawData',
                      'WINDOWS_SIGNER_SHA256', "Status -ne 'Valid'", "SignatureType -ne 'Authenticode'"):
            self.assertIn(token, script)

    def test_bundle_pin_reaches_private_stage_only_in_rehearsal(self):
        workflow = (Path(__file__).parents[1]/'workflows/windows-ci01.yml').read_text()
        main, probe = workflow.split('\n  preflight:')
        self.assertIn('AXIOM_AUTOSIGN_SHA256: ${{ vars.AXIOM_AUTOSIGN_SHA256 }}', main)
        self.assertNotIn('AXIOM_AUTOSIGN_SHA256', probe)
        env = dict.fromkeys(('SystemRoot','USERPROFILE','APPDATA','LOCALAPPDATA','RUNNER_TEMP',
                             'GITHUB_RUN_ID','GITHUB_JOB','GITHUB_REF','RUNNER_NAME','COMPUTERNAME',
                             'WINDOWS_SIGNER_SHA256'), 'fixture')
        env.update(AXIOM_AUTOSIGN_SHA256='a'*64, UNRELATED='unused')
        with patch.dict(os.environ, env, clear=True), patch.object(autosign.subprocess, 'run') as run:
            run.return_value.returncode = 0
            autosign.invoke(self.stage)
            child = run.call_args.kwargs['env']
            self.assertEqual(child['AXIOM_AUTOSIGN_SHA256'], 'a'*64)
            self.assertNotIn('UNRELATED', child)

    def test_no_fallback_or_output(self):
        folder = Path(__file__).parent
        script = (folder/'autosign.ps1').read_text()
        self.assertIn('call AutoSign.bat <NUL >NUL 2>&1', script)
        for name in ['autosign.ps1','autosign.py','finish.py','readiness.ps1']:
            code = (folder/name).read_text()
            for pattern in ('CurrentUser\\My','Set-AuthenticodeSignature','HasPrivateKey'):
                self.assertNotIn(pattern, code)
