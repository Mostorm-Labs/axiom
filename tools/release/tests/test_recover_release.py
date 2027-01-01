import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release import recover_release, registry_preflight
from tools.release.tests import test_parallel_policy as _fixture_test_parallel_policy


class RecoverReleaseTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        fixture = _fixture_test_parallel_policy.ParallelPolicy()
        fixture.setUp()
        self.identity, self.facts = fixture.identity, fixture.facts
        self.env = {'GITHUB_JOB':'resume', 'GITHUB_EVENT_NAME':'workflow_dispatch', 'AXIOM_AUTO_RECOVERY':'true',
                    'GH_TOKEN':'synthetic', 'GITHUB_RUN_ID':'99', 'RUNNER_TEMP':str(self.root),
                    'GITHUB_OUTPUT':str(self.root/'output')}

    def test_original_batch_is_used_and_staging_removed(self):
        self.identity['ref'] += '-rc.1'
        payload = {'files':{'fixture':'a'*64}, 'artifacts':{}, 'changelist':'**新增**\n- Web 支持缩放。'}
        coordinates = {registry_preflight.WEB:'3.1.0', registry_preflight.PROTOCOL:'3.1.0'}
        with patch.dict(os.environ, self.env, clear=True), \
                patch.object(recover_release.recovery_admission, 'event_from_environment', return_value={}), \
                patch.object(recover_release.recovery_admission, 'collect', return_value=(self.identity,self.facts)), \
                patch.object(recover_release.github_read, 'GitHubRead'), \
                patch.object(recover_release.subprocess, 'check_output', return_value=self.identity['sha']+'\n'), \
                patch.object(recover_release.registry_preflight, 'coordinates', return_value=coordinates), \
                patch.object(recover_release.recovery_payload, 'collect', return_value=(payload, '10:'+'b'*64)), \
                patch.object(recover_release.auto_release, 'deliver', return_value=(77,'c'*64)) as deliver:
            recover_release.main(os.environ)
            self.assertEqual(deliver.call_args.kwargs['identity']['run'], 42)
            self.assertEqual(deliver.call_args.kwargs['identity']['changelist'], payload['changelist'])
            self.assertEqual(os.environ['AXIOM_BUILD_NUMBER'], '250')
            self.assertEqual(os.environ['INCLUDE_MCP'], 'false')
            self.assertFalse((self.root/'axiom-publication-99').exists())
            self.assertEqual(json.loads((self.root/'output').read_text().split('delivery_files=',1)[1]), payload)

    def test_untrusted_or_changed_checkout_fails_before_delivery(self):
        with patch.dict(os.environ, self.env, clear=True), \
                patch.object(recover_release.recovery_admission, 'event_from_environment', return_value={}), \
                patch.object(recover_release.recovery_admission, 'collect', return_value=(self.identity,self.facts)), \
                patch.object(recover_release.github_read, 'GitHubRead'), \
                patch.object(recover_release.subprocess, 'check_output', return_value='b'*40), \
                patch.object(recover_release.auto_release, 'deliver') as deliver:
            with self.assertRaises(ValueError): recover_release.main(os.environ)
            deliver.assert_not_called()

    def test_main_only_workflow_guards_before_source_and_secrets(self):
        root = Path(recover_release.__file__).resolve().parents[2]
        workflow = (root/'.github/workflows/release-recovery.yml').read_text()
        for text in ("github.ref == 'refs/heads/main'", 'environment: axiom-release-publish',
                     'group: axiom-formal-publication', 'python3 -m tools.release.recover_release',
                     'checks: read', 'contents: write'):
            self.assertIn(text, workflow)
        admission = workflow.index('Authenticate the original completed release batch')
        self.assertLess(admission, workflow.index('Checkout authenticated original source'))
        self.assertLess(admission, workflow.index('secrets.AXIOM_RELEASE_IDENTITY'))
        self.assertLess(admission, workflow.index('secrets.AXIOM_NPM_TOKEN'))
