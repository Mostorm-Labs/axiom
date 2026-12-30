"""Exercise the release admission bridge without credentials or external writes."""
import json
from pathlib import Path
import unittest
from unittest.mock import patch

from tools.release import admission_consumer, registry_preflight, tag_admission, trusted_run, version_release
from tools.release.tests import test_trusted_run as _fixture_test_trusted_run


class AdmissionConsumer(unittest.TestCase):
    def setUp(self):
        fixture = _fixture_test_trusted_run.TrustedRun()
        fixture.setUp()
        self.event = fixture.event
        self.proof = dict(version='3.1.0', sha=self.event['sha'], tested='c'*40, checks=17,
                          recipient='age1'+'a'*58, include_mcp=True, run=42, attempt=1,
                          ref=self.event['ref'], build=17)
        self.packages = {registry_preflight.WEB:'3.1.0', registry_preflight.PROTOCOL:'3.1.0',
                         registry_preflight.MCP:'3.1.0'}

    def run_consumer(self, proof=None, packages=None):
        with patch.object(trusted_run, 'admit', return_value={}) as admit, \
                patch.object(registry_preflight, 'coordinates_at', return_value=packages or self.packages) as source, \
                patch.object(version_release, 'evidence', return_value=('b'*40, {'head':{'sha':'d'*40}})), \
                patch.object(tag_admission, 'version_scope_verified', return_value=True):
            result = admission_consumer.consume(self.event, json.dumps(self.proof if proof is None else proof),
                                                api=lambda _: None, recipient=self.proof['recipient'])
            admit.assert_called_once_with(self.event, 'config', api=unittest.mock.ANY)
            source.assert_called_once_with(self.event['sha'])
            return result

    def test_exact_proof_is_accepted(self):
        self.assertEqual(self.run_consumer(), self.proof)

    def test_foreign_runs_versions_and_forged_fields_are_rejected(self):
        for field, value in (('run', 43), ('run', True), ('attempt', 2), ('build', 18),
                             ('ref', 'refs/tags/v3.2.0'), ('sha', 'f'*40), ('version', '3.2.0'),
                             ('checks', True), ('tested', 'bad'), ('recipient', 'age1bad'),
                             ('include_mcp', 'true')):
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.run_consumer(self.proof | {field:value})
        with self.assertRaises(ValueError):
            self.run_consumer(self.proof | {'unexpected': True})
        with self.assertRaises(ValueError):
            self.run_consumer(self.proof, {registry_preflight.WEB:'3.2.0', registry_preflight.PROTOCOL:'3.2.0'})
        with self.assertRaises(ValueError):
            self.run_consumer(self.proof, {registry_preflight.WEB:'3.1.0', registry_preflight.PROTOCOL:'3.1.0'})

    def test_untrusted_job_cannot_use_a_valid_output(self):
        with patch.object(trusted_run, 'admit', side_effect=ValueError('not authorized')), \
                patch.object(registry_preflight, 'coordinates_at') as source, self.assertRaises(ValueError):
            admission_consumer.consume(self.event, json.dumps(self.proof), api=lambda _: None,
                                       recipient=self.proof['recipient'])
        source.assert_not_called()

    def test_foreign_recipient_or_pr_evidence_cannot_be_adopted(self):
        with self.assertRaises(ValueError):
            admission_consumer.consume(self.event, json.dumps(self.proof), api=lambda _: None,
                                       recipient='age1'+'b'*58)
        with patch.object(trusted_run, 'admit', return_value={}), \
                patch.object(version_release, 'evidence', side_effect=ValueError('unverified PR')), \
                self.assertRaises(ValueError):
            admission_consumer.consume(self.event, json.dumps(self.proof), api=lambda _: None,
                                       recipient=self.proof['recipient'])

    def test_shadow_workflow_connects_output_before_legacy_credentials(self):
        root = Path(__file__).resolve().parents[3]/'.github/workflows'
        wrapper = (root/'sdk-preview-release.yml').read_text()
        self.assertIn("admission_proof: ${{ needs.shadow-admission.outputs.read_only_proof || '' }}", wrapper)
        workflow = (root/'sdk-execute.yml').read_text()
        job = workflow.split('  credentials:\n', 1)[1].split('  identity:\n', 1)[0]
        guard = job.split('      - name: Checkout trusted admission consumer (shadow)', 1)[1].split('      - uses: actions/checkout@', 1)[0]
        self.assertIn("startsWith(github.ref, 'refs/tags/v')", guard)
        self.assertIn('python3 -m tools.release.admission_consumer', guard)
        self.assertIn('Control cleanup failed', guard)
        self.assertNotIn('secrets.', guard)
        identity = workflow.split('  identity:\n', 1)[1].split('  browser-probe:\n', 1)[0]
        self.assertIn('python3 -m tools.release.admission_consumer identity', identity)
        self.assertIn('ADMISSION_PROOF: ${{ needs.credentials.outputs.admission }}', identity)
        self.assertLess(identity.index('Verify same-run automatic identity (shadow)'),
                        identity.index('Check release identity, notification routing and worker rules'))

    def test_identity_job_checks_its_own_assignment(self):
        with patch.object(trusted_run, 'admit') as admit, \
                patch.object(registry_preflight, 'coordinates_at', return_value=self.packages), \
                patch.object(version_release, 'evidence', return_value=('b'*40, {'head':{'sha':'d'*40}})), \
                patch.object(tag_admission, 'version_scope_verified', return_value=True):
            admission_consumer.consume(self.event, json.dumps(self.proof), api=lambda _: None,
                                       recipient=self.proof['recipient'], role='identity')
            self.assertEqual(admit.call_args.args[1], 'identity')
            with self.assertRaises(ValueError):
                admission_consumer.consume(self.event, json.dumps(self.proof), api=lambda _: None,
                                           recipient=self.proof['recipient'], role='publisher')

    def test_automatic_source_is_isolated_from_legacy_callers(self):
        root = Path(__file__).resolve().parents[3]/'.github/workflows'
        sdk = (root/'sdk-execute.yml').read_text()
        source = sdk.split('  source-auto:\n', 1)[1].split('  regression-proof:\n', 1)[0]
        self.assertIn('uses: ./.github/workflows/release-source-auto.yml', source)
        self.assertIn('admission_proof: ${{ inputs.admission_proof }}', source)
        credentials = sdk.split('  credentials:\n', 1)[1].split('  identity:\n', 1)[0]
        self.assertIn('needs: [source, source-auto]', credentials)
        self.assertIn("needs.source-auto.result == 'success'", credentials)
        self.assertIn("needs.source.result == 'success'", credentials)
        auto = (root/'release-source-auto.yml').read_text()
        self.assertIn('python3 -m tools.release.admission_consumer source', auto)
        self.assertIn("startsWith(github.ref, 'refs/tags/v')", auto)
        self.assertNotIn('secrets.', auto)
        legacy = (root/'release-source.yml').read_text()
        self.assertNotIn('admission_consumer', legacy)
