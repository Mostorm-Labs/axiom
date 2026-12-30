"""Synthetic PE fixtures and an inert queue. No host tools or certificate stores."""
import hashlib
import os
from pathlib import Path
import struct
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import autosign
import product


def image(dll):
    data = bytearray(512)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 60, 128)
    data[128:134] = b'PE\0\0\x64\x86'
    data[151] = 32 if dll else 0
    data[152:154] = b'\x0b\x02'
    return data


SYSTEM_ROOT = os.environ.get('SystemRoot', '')
POWERSHELL = shutil.which('pwsh') or shutil.which('powershell')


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
                   AXIOM_RUN_SIGNER_DIGEST='a'*64)
        for ctx in [patch.dict(os.environ, env, clear=True), patch.object(autosign, 'qualified', return_value=True)]:
            ctx.start()
            self.addCleanup(ctx.stop)

    @patch.object(product, 'qualified', return_value=True)
    def test_product_pair(self, qualified):
        def run(action):
            return product.process(self.root, self.repo, self.expected, action, receipts)

        receipts = {}
        self.assertEqual(run('prepare').split(), [self.expected[p.name] for p in reversed(self.inputs)])
        for kind, src in zip(('EXE', 'DLL'), reversed(self.inputs)):
            stage = self.root/'product'/kind/'autosign'
            self.assertEqual(list(stage.iterdir()), [stage/src.name])
            queue = stage/'private/all_files'
            queue.mkdir(parents=True)
            data = bytearray(src.read_bytes())
            struct.pack_into('<II', data, 296, 512, 8)
            output = queue/src.name
            output.write_bytes(data + b'fixture!')
            receipts[kind] = run(kind)
        output.write_bytes(data + b'changed!')
        with self.assertRaisesRegex(ValueError, 'Verified bytes'):
            run('commit')
        output.write_bytes(data + b'fixture!')
        write = Path.write_bytes
        def fail_second(path, payload):
            if path == self.inputs[0] and payload.endswith(b'fixture!'):
                raise OSError('second write')
            return write(path, payload)
        with patch.object(Path, 'write_bytes', fail_second), self.assertRaises(OSError):
            run('commit')
        for src in self.inputs:
            self.assertEqual(product.digest(src.read_bytes()), self.expected[src.name])
        qualified.return_value = False
        with self.assertRaises(ValueError):
            run('commit')
        qualified.return_value = True
        run('commit')
        self.assertTrue(all(p.read_bytes().endswith(b'fixture!') for p in self.inputs))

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
                      'AXIOM_RUN_SIGNER_DIGEST', "Status -ne 'Valid'", "SignatureType -ne 'Authenticode'"):
            self.assertIn(token, script)

        self.assertLess(script.index('exit 54'), script.index('exit 53'))

    @unittest.skipUnless(POWERSHELL, 'requires PowerShell for synthetic signature checks')
    def test_wrong_signer_without_timestamp_stops_before_dll(self):
        with patch.object(autosign, 'powershell') as ps:
            autosign.verify(self.inputs[1])
        script = ps.call_args.args[0][1]
        import diagnostic
        fake = """
function Get-AuthenticodeSignature {
    param($LiteralPath)
    [pscustomobject]@{Status='Valid'; SignatureType='Authenticode'; TimeStamperCertificate=$null
        SignerCertificate=[pscustomobject]@{RawData=[byte[]](1,2,3)}}
}
"""
        for pin, code in [('a'*64, 54), (hashlib.sha256(bytes([1,2,3])).hexdigest(), 53)]:
            result = subprocess.run([POWERSHELL, '-NoProfile', '-NonInteractive', '-Command',
                                     f"$env:AXIOM_RUN_SIGNER_DIGEST='{pin}'\n"+fake+script],
                                    env=dict(os.environ, SystemRoot=SYSTEM_ROOT), capture_output=True)
            self.assertEqual(result.returncode, code)
            env = dict.fromkeys(('SystemRoot','USERPROFILE','APPDATA','LOCALAPPDATA','GITHUB_JOB',
                                 'GITHUB_REF','RUNNER_NAME','COMPUTERNAME'), 'hidden')
            with patch.dict(os.environ, env), patch.object(autosign.subprocess, 'run', return_value=result):
                with self.assertRaises(RuntimeError) as raised:
                    autosign.verify(self.inputs[1])
                self.assertEqual(isinstance(raised.exception, autosign.ItemFailure), code == 53)

    def test_private_stage_needs_no_external_tool_pin(self):
        env = dict.fromkeys(('SystemRoot','USERPROFILE','APPDATA','LOCALAPPDATA','RUNNER_TEMP',
                             'GITHUB_RUN_ID','GITHUB_JOB','GITHUB_REF','RUNNER_NAME','COMPUTERNAME',
                             'AXIOM_RUN_SIGNER_DIGEST'), 'fixture')
        env.update(UNRELATED='unused')
        with patch.dict(os.environ, env, clear=True), patch.object(autosign.subprocess, 'run') as run:
            run.return_value.returncode = 0
            autosign.invoke(self.stage)
            child = run.call_args.kwargs['env']
            self.assertEqual(child['AXIOM_RUN_SIGNER_DIGEST'], 'fixture')
            self.assertNotIn('UNRELATED', child)

    def test_no_fallback_or_output(self):
        folder = Path(__file__).parent
        script = (folder/'autosign.ps1').read_text()
        self.assertIn('call AutoSign.bat <NUL >NUL 2>&1', script)
        for name in ['autosign.ps1','autosign.py','finish.py','readiness.ps1']:
            code = (folder/name).read_text()
            for pattern in ('CurrentUser\\My','Set-AuthenticodeSignature','HasPrivateKey'):
                self.assertNotIn(pattern, code)

    def test_fixed_exits_only(self):
        env = dict.fromkeys(('SystemRoot','USERPROFILE','APPDATA','LOCALAPPDATA','GITHUB_JOB',
                             'GITHUB_REF','RUNNER_NAME','COMPUTERNAME'), 'hidden')
        with patch.dict(os.environ, env), patch.object(autosign.subprocess, 'run') as run, patch('builtins.print') as log:
            for status, label in enumerate(('script-preflight','certificate','private-stage','snapshot',
                                             'tool-copy','queue','working-directory','cmd-launch',
                                             'batch-nonzero','location-cleanup'), 31):
                run.return_value.returncode = status
                with self.assertRaises(RuntimeError):
                    autosign.invoke(self.stage)
                log.assert_called_with('AutoSign','batch',label)
                self.assertEqual(run.call_args.kwargs['stderr'], autosign.subprocess.DEVNULL)
                self.assertEqual(run.call_args.kwargs['stdout'], autosign.subprocess.DEVNULL)
            for path, kind in zip(self.inputs, ('DLL','EXE')):
                for status, label in [(1,'startup-or-unclassified'), (51,'signature-query'),
                                      (52,'authenticode'), (53,'timestamp'), (54,'signer')]:
                    run.return_value.returncode = status
                    with self.assertRaises(RuntimeError) as raised:
                        autosign.verify(path)
                    self.assertEqual(isinstance(raised.exception, autosign.ItemFailure), status == 53)
                    log.assert_called_with('AutoSign',kind,label)
            run.side_effect = OSError('hidden')
            with self.assertRaisesRegex(RuntimeError, '^PowerShell start failed$'):
                autosign.invoke(self.stage)
            self.assertNotIn('hidden', str(log.call_args_list))

    def test_one_file_per_private_queue(self):
        for src in reversed(self.inputs):
            root = self.root/src.suffix[1:].upper()
            root.mkdir()
            path = root/src.name
            path.write_bytes(src.read_bytes())
            def tool(stage):
                self.assertEqual(list(stage.iterdir()), [stage/src.name])
                queue = stage/'private/all_files'
                queue.mkdir(parents=True)
                data = bytearray(path.read_bytes())
                struct.pack_into('<II', data, 296, 512, 8)
                (queue/path.name).write_bytes(data + b'fixture!')
            with patch.object(autosign,'invoke',tool), patch.object(autosign,'verify') as verify:
                autosign._batch(root, (path,), self.expected, product=False)
                verify.assert_called_once_with(root/'autosign/private/all_files'/path.name)
                self.assertFalse((root/'autosign').exists())
                self.assertEqual(path.read_bytes(),src.read_bytes())
        with self.assertRaises(ValueError):
            autosign._batch(self.root, self.inputs, self.expected, product=False)

    def test_isolated_failures_and_cleanup(self):
        import diagnostic
        base = self.root.parent/'sdk-8'
        base.mkdir()
        for kind, src in zip(('EXE','DLL'), reversed(self.inputs)):
            def compile_one(root, requested):
                path = root/src.name
                path.write_bytes(src.read_bytes())
                return path
            with patch.object(diagnostic,'fixture',side_effect=compile_one):
                digest = diagnostic.process(base,kind,'prepare',None)
                with self.assertRaises(ValueError):
                    diagnostic.process(base,kind,'prepare',None)
            queue = base/kind/'autosign/private/all_files'
            queue.mkdir(parents=True)
            output = queue/src.name
            data = bytearray(src.read_bytes())
            output.write_bytes(data)
            self.assertEqual(diagnostic.process(base,kind,'check',digest),'unchanged')
            struct.pack_into('<II', data, 296, 512, 8)
            output.write_bytes(data + b'fixture!')
            self.assertEqual(diagnostic.process(base,kind,'check',digest),hashlib.sha256(output.read_bytes()).hexdigest())
            with self.assertRaises(ValueError):
                diagnostic.process(base,kind,'check','bad')
            (queue/'extra').touch()
            with self.assertRaises(ValueError):
                diagnostic.process(base,kind,'check',digest)
            with patch.object(diagnostic.shutil,'rmtree',side_effect=OSError()):
                with self.assertRaises(OSError):
                    diagnostic.process(base,kind,'cleanup',None)
            self.assertEqual(diagnostic.process(base,kind,'cleanup',None),'absent')
            self.assertEqual(list(base.iterdir()),[])

    def test_pinned_diagnostic_runtime(self):
        import re
        folder = Path(__file__).parent
        tools = (folder/'windows-tools.ps1').read_text()
        helper = (folder/'fixture-python.ps1').read_text()
        for key in (r'[0-9a-f]{64}', r'https://api.nuget.org/[^ ]+'):
            self.assertEqual(re.findall(key, tools), re.findall(key, helper))
        create = helper.split('function New-FixturePython')[1]
        self.assertLess(create.index('Assert-FixtureArchive'), create.index('tar.exe'))
        self.assertLess(create.index('sys.version_info'), create.index('return $exe'))
        for name in ('diagnostic.ps1', 'test-diagnostic.ps1'):
            script = (folder/name).read_text()
            self.assertIn('New-FixturePython', script)
            entry = (folder/'fixture-sign.ps1').read_text() if name == 'diagnostic.ps1' else script
            self.assertIn('& $exe -E -s -S -B -u "$PSScriptRoot/diagnostic.py"', entry)
            self.assertNotRegex(script, r'(?m)^\s*(python|py) ')

    def test_diagnostic_workflow(self):
        workflow = (Path(__file__).parents[1]/'workflows/windows-ci01.yml').read_text()
        job = workflow.split('\n  diagnostic:\n')[1].split('\n  deploy:\n')[0]
        for token in ("inputs.mode == 'diagnostic'", 'inputs.expected_sha == github.sha',
                      'github.run_attempt == 1', "github.actor_id == '136231429'", 'windows-ci-01',
                      'ref: ${{ github.sha }}', '*check', 'readiness.ps1 -Recheck', '*cleanup'):
            self.assertIn(token, job)
        self.assertNotIn('continue-on-error', job)
        guard = (Path(__file__).parent/'diagnostic.ps1').read_text()
        self.assertIn("if ($result -ceq 'item-failed' -and $Kind -ceq 'EXE')", guard)
        self.assertIn("if ($result -cne 'verified')", guard)
        self.assertLess(guard.index('if (!$clean)'),guard.index("if ($result -ceq 'item-failed'"))
        self.assertNotIn('autosign._batch', (Path(__file__).parent/'diagnostic.py').read_text())
        self.assertEqual(job.count('*admit'), 3)
        self.assertEqual(job.count('readiness.ps1 -Recheck'), 2)
        self.assertLess(job.index('-Kind EXE'),job.rindex('*admit'))
        self.assertLess(job.rindex('*admit'),job.index('-Kind DLL'))
        for item in ('exe','dll'):
            self.assertIn(f"steps.sample_{item}.outputs.result != 'verified'",job)
        for token in ('main','round.ps1','deploy.ps1','upload-artifact','dispatch.ps1'):
            self.assertNotIn(token, job)

    def test_cleanup_preserves_primary_error(self):
        with patch.object(autosign.shutil, 'rmtree', side_effect=OSError('hidden')):
            with self.assertRaisesRegex(RuntimeError, '^primary$'):
                self.run_pair(lambda _: (_ for _ in ()).throw(RuntimeError('primary')))

    def test_fixture_compiler_is_fixed_and_isolated(self):
        import diagnostic
        import subprocess
        def compiler(args, **kwargs):
            self.assertEqual(kwargs['cwd'], self.root)
            self.assertNotIn('CL', kwargs['env'])
            self.assertNotIn('LINK', kwargs['env'])
            self.assertIn('/nodefaultlib', args)
            output = args[args.index('/incremental:no')+1].split(':')[1]
            self.assertIn(output, ('axiom.dll','axiom_example.exe'))
            (self.root/output).write_bytes(image(output.endswith('.dll')))
        tool = str(self.root/'MSVC/14.51.111/bin/Hostx64/x64/cl.exe')
        with patch.dict(os.environ, {'ProgramFiles(x86)':'x','SystemRoot':'x','CL':'hidden','LINK':'hidden'}), \
                patch.object(subprocess,'check_output',return_value=tool.encode()), \
                patch.object(subprocess,'run',side_effect=compiler) as run:
            for kind, src in zip(('EXE','DLL'),reversed(self.inputs)):
                self.assertEqual(diagnostic.fixture(self.root,kind),self.root/src.name)
            self.assertEqual(run.call_count,2)
