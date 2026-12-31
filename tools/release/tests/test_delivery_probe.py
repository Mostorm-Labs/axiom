"""No credentials, hosts, user packages or non-local network requests."""
from contextlib import redirect_stdout
import io
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.release import candidate_refs, candidate_run, delivery_probe as probe, registry_preflight


class ProbeTests(unittest.TestCase):
    def test_only_fixed_registry_reads_and_sanitized_output(self):
        def read(path):
            if path == '/-/whoami':
                return 200, {'username':'private-fixture'}
            if path.endswith('/2.12.7'):
                return 404, {'error':"this version doesn't exist: 2.12.7"}
            if path == '/@mostorm%2faxiom/2.12.4':
                return 200, dict(name=registry_preflight.WEB,version='2.12.4')
            self.assertIn(path, ('/@mostorm%2faxiom','/@mostorm%2faxiom-protocol'))
            return 200, dict(name=path[1:].replace('%2f','/'),versions={'2.12.4':{}},**{'dist-tags':{'latest':'2.12.4'}})

        log = io.StringIO()
        with patch.object(registry_preflight,'get',side_effect=read), redirect_stdout(log):
            probe.registry()
        self.assertNotIn('private-fixture',log.getvalue())
        self.assertIn('checking=protocol_availability',log.getvalue())
        with patch.object(registry_preflight,'get',return_value=(403,{})), self.assertRaises(ValueError):
            probe.registry()

    def test_same_sha_wrong_run_stops_before_fetch(self):
        foreign = SimpleNamespace(candidate=probe.CANDIDATE,run=41,attempt=1,build=265,manifest_sha256=probe.MANIFEST)
        with patch.object(candidate_refs,'promoted',return_value=foreign), patch.object(candidate_run,'inspect') as verify:
            with self.assertRaises(ValueError):
                probe.archives(SimpleNamespace(api=None),None)
            verify.assert_not_called()

    def test_cleanup_and_credential_separation_even_on_failure(self):
        for fail in ('archive','consumer',None):
            with tempfile.TemporaryDirectory() as root, patch.dict(os.environ,dict(
                    RUNNER_TEMP=root,GH_TOKEN='fake'),clear=True):
                def archives(reader, folder):
                    (folder/'staged').write_bytes(b'fixture')
                    if fail == 'archive':
                        raise ValueError()
                def consume(folder):
                    self.assertNotIn('GH_TOKEN',os.environ)
                    self.assertNotIn('NODE_AUTH_TOKEN',os.environ)
                    if fail == 'consumer':
                        raise SystemExit('private-fixture')
                log = io.StringIO()
                with redirect_stdout(log), patch.object(probe,'archives',archives), patch.object(probe,'consumers',consume):
                    if fail:
                        with self.assertRaises((ValueError,SystemExit)):
                            probe.originals()
                    else:
                        probe.originals()
                self.assertFalse(list(Path(root).iterdir()))
                self.assertEqual(log.getvalue(),'cleanup=ok\n')

    def test_manual_main_only_separate_hosted_jobs(self):
        workflow = (Path(__file__).resolve().parents[3]/'.github/workflows/sdk-delivery-probe.yml').read_text()
        registry, originals = workflow.split('\n  originals:\n')
        for forbidden in ('push:', 'pull_request:', 'write', 'self-hosted', 'upload-artifact'):
            self.assertNotIn(forbidden,workflow)
        for required in ('github.ref_protected','github.sha == inputs.reviewed_sha',"actor.permission !== 'admin'",
                         'github.run_attempt == 1', 'workflow_dispatch:', 'NODE_AUTH_TOKEN: ${{ secrets.AXIOM_NPM_TOKEN }}'):
            self.assertIn(required,registry)
        self.assertNotIn(probe.SHA,registry)
        self.assertNotIn('secrets.',originals)
        self.assertIn(probe.SHA,originals)
        self.assertEqual(workflow.count('runs-on: ubuntu-24.04'),2)
