"""Synthetic CI-01 evidence. Never invoke a real signer or desktop."""
from contextlib import chdir
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch
import zipfile

from tools.release import age_tool, candidate, local_delivery as delivery, windows_source
from tools.release.tests.test_exchange import ENV, RUN, SHA


WINDOWS = dict(ENV, RUNNER_ENVIRONMENT='self-hosted', RUNNER_NAME='windows-ci-01',
               RUNNER_OS='Windows', GITHUB_JOB='build-windows', MANUAL_RELEASE='false',
               GITHUB_ACTOR='luckievan', GITHUB_ACTOR_ID='136231429', GITHUB_TRIGGERING_ACTOR='luckievan',
               GITHUB_WORKFLOW_SHA=SHA, CONTROL_SHA=SHA, CI01_ADMITTED=RUN+'/'+SHA,
               WINDOWS_RECIPIENT=ENV['AXIOM_RECIPIENT'], PARENT_RUN=RUN, DELIVER='true')


class WindowsRelease(TestCase):
    def test_preinstalled_endpoint_compatibility(self):
        desktop = delivery.REPO/'.github/desktop'
        baseline = (desktop/'endpoint.ps1').read_bytes().replace(b'\r\n', b'\n')
        self.assertEqual(hashlib.sha256(baseline).hexdigest(),
                         'f105524e98611e785854df6de61201ae8d6ce973423bf09fe3cf01641f97be5b')
        dispatch = (desktop/'dispatch.ps1').read_text()
        self.assertLess(dispatch.index('Get-DesktopEndpoint'), dispatch.index('New-ReleaseTask'))
        self.assertLess(dispatch.index('New-ReleaseTask'), dispatch.index('Invoke-DesktopEndpoint'))
        readiness = (desktop/'readiness.ps1').read_text()
        self.assertIn('$env:AXIOM_RUN_SIGNER_DIGEST = Get-LeafDigest $state.leaf', readiness)
        self.assertIn('Test-AxiomLeaf $state.leaf $env:AXIOM_RUN_SIGNER_DIGEST', readiness)
        self.assertNotIn('AXIOM_WINDOWS_SIGNER_SHA256', readiness)
        self.assertNotIn('$hasPin', readiness)

    def test_managed_certificate_is_the_only_production_signer_input(self):
        desktop = delivery.REPO/'.github/desktop'
        readiness = (desktop/'readiness.ps1').read_text()
        helper = (desktop/'compatibility.ps1').read_text()
        self.assertIn('Get-RxLeaf', readiness)
        self.assertIn('Get-LeafDigest $state.leaf', readiness)
        self.assertIn('Test-AxiomLeaf $state.leaf $env:AXIOM_RUN_SIGNER_DIGEST', readiness)
        self.assertIn('Rehearsal identity changed', readiness)
        for field in ('NotBefore', 'NotAfter', '1.3.6.1.5.5.7.3.3'):
            self.assertIn(field, helper)
        for workflow in ('sdk-execute.yml', 'windows-ci01.yml'):
            text = (delivery.REPO/'.github/workflows'/workflow).read_text()
            self.assertNotIn('AXIOM_WINDOWS_SIGNER_SHA256', text)
            self.assertNotIn('vars.AXIOM_RUN_SIGNER_DIGEST', text)
        fixture = (desktop/'fixture-sign.ps1').read_text()
        for field in ("Status -ne 'Valid'", "SignatureType -ne 'Authenticode'",
                      'SignerCertificate.RawData', 'TimeStamperCertificate'):
            self.assertIn(field, fixture)

    def test_scope(self):
        for e in (WINDOWS, WINDOWS | dict(GITHUB_EVENT_NAME='workflow_dispatch', MANUAL_RELEASE='true')):
            self.assertTrue(windows_source.release(e))
            command = [sys.executable, '-I', str(delivery.REPO/'.github/desktop/ci01.py')]
            self.assertEqual(subprocess.run(command, env=dict(os.environ, **e)).returncode, 0)
            self.assertNotEqual(subprocess.run(command, env=dict(os.environ, **(e | {'CI01_ADMITTED':''}))).returncode, 0)
            for key in e.keys() - {'GH_TOKEN', 'AXIOM_RECIPIENT'}:
                with self.subTest(key=key):
                    self.assertFalse(windows_source.release(e | {key:'wrong'}))
            for change in (dict(AXIOM_BUILD_NUMBER='0', GITHUB_RUN_NUMBER='0'),
                           dict(GITHUB_EVENT_NAME='pull_request'), dict(RUNNER_NAME='windows-ci-02'),
                           dict(GITHUB_JOB='rehearse'), dict(GITHUB_REF='refs/heads/main')):
                self.assertFalse(windows_source.release(e | change))
            with patch.object(candidate, 'check_graph', return_value='f'*64):
                self.assertEqual(candidate.inspect('windows', e), {'windows':'f'*64})
                with self.assertRaises(ValueError):
                    candidate.inspect('windows', e | dict(RUNNER_ENVIRONMENT='github-hosted'))

    def test_record_requires_signed_digests_and_consumer_proof(self):
        root = Path(self.enterContext(TemporaryDirectory())).resolve()
        binding = f'1306396623/{RUN}/1/{SHA}'
        workspace = root / ('AxiomUI-' + hashlib.sha256(binding.encode()).hexdigest()[:32])
        workspace.mkdir()
        self.enterContext(chdir(root))
        proof = root/'out/b/windows-consumers.json'
        proof.parent.mkdir(parents=True)
        folder = root/'packages'
        folder.mkdir()
        self.enterContext(patch.dict(os.environ, WINDOWS, clear=True, ROOT=str(root), RUNNER_TEMP=str(root),
                                     ProgramData=str(root), AXIOM_WINDOWS_RUN_ROOT=str(workspace),
                                     WINDOWS_PROOF=str(proof), GITHUB_STEP_SUMMARY=str(root/'summary'),
                                     GITHUB_OUTPUT=str(root/'outputs')))
        self.assertEqual(age_tool.cache_root(), workspace/('sdk-'+RUN)/'age')
        with zipfile.ZipFile(folder/'axiom-sdk-windows.zip','w') as z:
            z.writestr('bin/axiom.dll', b'sdk')
        with zipfile.ZipFile(folder/'axiom-demo-windows.zip','w') as z:
            z.writestr('axiom.dll', b'sdk')
            z.writestr('axiom_example.exe', b'app')
        digests = {p.name:delivery.sha256(p) for p in folder.iterdir()}
        data = dict(revision=SHA, run=RUN, version=delivery.identity()['sdk_version'], digests=digests)
        for change in (dict(revision='b'*40), dict(version='2.10.12.0'), dict(run='999'), dict(digests={})):
            proof.write_text(json.dumps(data | change))
            with self.assertRaisesRegex(ValueError, 'consumer proof'):
                delivery.record('windows')
        proof.write_text(json.dumps(data))
        signed = proof.with_name('signed-digests.json')
        signed.write_text('{}')
        with self.assertRaisesRegex(ValueError, 'signed desktop batch'):
            delivery.record('windows')
        signed.write_text(json.dumps(digests))
        with patch.object(candidate, 'check_graph', return_value='f'*64), patch.object(delivery,'verify_authenticode') as check:
            delivery.record('windows')
            self.assertEqual(check.call_count, 3)
        receipt = json.loads((root/'outputs').read_text().split('=',1)[1])
        self.assertEqual(receipt['authenticode'], 'verified')
        self.assertEqual(receipt['digests'], digests)
        for name, digest in digests.items():
            self.assertEqual(delivery.sha256(delivery.stage_path()/name), digest)

    def test_release_workflow(self):
        workflow = (delivery.REPO/'.github/workflows/sdk-execute.yml').read_text()
        self.assertNotIn('without Authenticode assurance', workflow)
        source = workflow.split('  source:\n', 1)[1].split('  source-auto:\n', 1)[0]
        self.assertIn("github.event_name != 'workflow_dispatch' || github.ref != 'refs/tags/v2.10.12'", source)
        relay = workflow.split('\n  windows-relay:\n')[1].split('\n  native-sdk:')[0]
        self.assertIn('environment: axiom-windows-relay', relay)
        self.assertNotIn('AXIOM_XFER_', relay)
        self.assertNotIn('upload-artifact', relay)
        self.assertIn('runs-on: ubuntu-24.04', relay)
        job = workflow.split('\n  build-windows:\n')[1].split('\n  windows-relay:')[0]
        for term in ('windows-build-signing', 'windows-ci-01', 'group: axiom-ci01', 'permissions: *mac-read',
                     'job)).workflow_sha', 'persist-credentials: false', 'needs.identity.outputs.build_number'):
            self.assertIn(term, job)
        for term in ('secrets.', ': write', 'windows-2025', 'windows-ci-02', 'environment:', 'AXIOM_STORE_TOKEN'):
            self.assertNotIn(term, job)
        order = ['readiness.ps1', 'verify.cmd', 'round.ps1 unsigned\n', '-SignAfterAdmission',
                 'round.ps1 signed', 'local_delivery windows', 'local_delivery upload',
                 'actions/upload-artifact', 'id: cleanup']
        offsets = [job.index(t) for t in order]
        self.assertEqual(offsets, sorted(offsets))
        for start, stop in zip(offsets[1:5], offsets[2:6]):
            self.assertRegex(job[start:stop], r'[&*]admit')
        self.assertNotIn('continue-on-error', job[offsets[0]:])
