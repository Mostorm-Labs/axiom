import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location('handoff_probe', ROOT / '.github/desktop/handoff-probe.py')
probe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(probe)


class SyntheticOperations:
    def __init__(self):
        self.calls = []
        self.parent = None
        self.fail = None
        self.unsafe = False

    def inspect(self, target, temp):
        if self.parent:
            return self.parent
        if not target.exists():
            return 'child_missing'
        return 'child_access' if self.unsafe else 'secure'

    def create(self, target, temp):
        self.calls.append((target.name, temp.name))
        target.mkdir(exist_ok=True)
        return 'process_nonzero' if self.fail == len(self.calls) else 'ok'


class HandoffProbeTests(unittest.TestCase):
    def test_new_existing_and_owned_cleanup(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            other = root / 'unrelated'
            other.mkdir()
            ops = SyntheticOperations()
            self.assertEqual(probe.probe(root, '42', ops),
                             {'sdk':'ok', 'sdk_call':'ok', 'delivery':'ok', 'delivery_call':'ok',
                              'existing':'ok', 'existing_call':'ok', 'cleanup':'removed'})
            self.assertEqual([item[1] for item in ops.calls], [root.name, 'tmp', 'tmp'])
            self.assertEqual(list(root.iterdir()), [other])

    def test_foreign_or_unsafe_paths_are_never_removed(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            foreign = root / 'axiom-probe-sdk-42'
            foreign.mkdir()
            ops = SyntheticOperations()
            self.assertEqual(probe.probe(root, '42', ops), {'sdk':'preexisting', 'cleanup':'not_created'})
            self.assertTrue(foreign.is_dir())
            self.assertFalse(ops.calls)
        with tempfile.TemporaryDirectory() as directory:
            ops = SyntheticOperations()
            ops.parent = 'parent_write'
            self.assertEqual(probe.probe(Path(directory), '42', ops), {'sdk':'parent_write', 'cleanup':'not_created'})
            self.assertFalse(ops.calls)

    def test_failed_child_is_classified_and_only_safe_owned_paths_are_removed(self):
        with tempfile.TemporaryDirectory() as directory:
            ops = SyntheticOperations()
            ops.fail = 2
            result = probe.probe(Path(directory), '42', ops)
            self.assertEqual(result, {'sdk':'ok', 'sdk_call':'ok', 'delivery':'child_process',
                                      'delivery_call':'process_nonzero', 'cleanup':'failed'})
            self.assertTrue((Path(directory) / 'axiom-probe-delivery-42').exists())
        with tempfile.TemporaryDirectory() as directory:
            ops = SyntheticOperations()
            ops.unsafe = True
            result = probe.probe(Path(directory), '42', ops)
            self.assertEqual(result, {'sdk':'child_access', 'sdk_call':'ok', 'cleanup':'failed'})
            self.assertTrue((Path(directory) / 'axiom-probe-sdk-42').is_dir())
        with self.assertRaises(ValueError):
            probe.probe(Path('/tmp'), '../42', SyntheticOperations())

    def test_child_receives_only_allowlisted_environment_and_output_is_classified(self):
        with patch.dict(os.environ, {'SystemRoot':'C:/Windows', 'GH_TOKEN':'synthetic-secret'}, clear=True), \
                patch.object(subprocess, 'run') as run:
            run.return_value.returncode = 0
            run.return_value.stdout = b'child_owner\r\n'
            ops = probe.Operations('fixed script')
            self.assertEqual(ops.inspect(Path('C:/test'), Path('C:/temp')), 'child_owner')
            self.assertNotIn('GH_TOKEN', run.call_args.kwargs['env'])
            run.return_value.stdout = b'unexpected sensitive output'
            self.assertEqual(ops.inspect(Path('C:/test'), Path('C:/temp')), 'inspection_error')
            run.side_effect = subprocess.TimeoutExpired('synthetic', 45)
            self.assertEqual(ops.create(Path('C:/test'), Path('C:/temp')), 'process_timeout')

    def test_workflow_is_manual_guarded_and_has_no_publisher_or_signer(self):
        text = (ROOT / '.github/workflows/ci01-handoff-probe.yml').read_text()
        self.assertIn('workflow_dispatch:', text)
        for token in ('refs/heads/main', 'github.ref_protected', 'github.actor_id', 'github.run_attempt == 1',
                      'github.event.inputs.reviewed_sha == github.sha', 'group: axiom-ci01',
                      'windows-ci-01', 'runner_id !== 464', 'windows-build-signing',
                      'tag.object.type', 'annotated.object.sha !== source', 'data.sha !== expected'):
            self.assertIn(token, text)
        for forbidden in ('pull_request:', 'schedule:', 'secrets.', 'contents: write', 'actions: write',
                          'WECOM_ROBOTS_KEY', 'AXIOM_NPM_TOKEN', 'AXIOM_RELEASE_IDENTITY', 'signing.ps1'):
            self.assertNotIn(forbidden, text)
        self.assertLess(text.index('github.rest.git.getRef'), text.index('github.rest.repos.getContent'))
        script = text.split('          script: |\n', 1)[1]
        script = '\n'.join(line[12:] for line in script.splitlines())
        parser = "new (Object.getPrototypeOf(async function(){}).constructor)('github','context','core','process','require',process.argv[1])"
        subprocess.run(['node', '-e', parser, script], check=True, capture_output=True)


if __name__ == '__main__':
    unittest.main()
