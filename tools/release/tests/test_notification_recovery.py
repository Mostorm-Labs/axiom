import copy
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release import notification_recovery, notification_guard, notification_status
from tools.release.tests.test_release_recovery_e2e import InMemoryGitHub


class NotificationRecoveryTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.world = InMemoryGitHub(Path(temp.name))
        self.history, self.sends = [], []
        self.values = {'GITHUB_JOB':'notify-only', 'AXIOM_AUTO_NOTIFY':'true', 'GH_TOKEN':'synthetic',
                       'WECOM_ROBOTS_KEY':'fixture'}
        self.event = {'publication_run':42, 'publication_attempt':1, 'operation':'notify'}

    def test_original_publisher_requires_exact_run_and_attempt(self):
        source = notification_recovery.publication_source(event=self.event, identity=self.world.identity,
                    digest='a'*64, release_id=10, api=lambda _: self.fail('unexpected API'))
        self.assertIsNone(source)
        with self.assertRaises(KeyError):
            notification_recovery.publication_source(event=self.event | {'publication_attempt':2},
                identity=self.world.identity, digest='a'*64, release_id=10, api=lambda _: {})

    def test_recovered_publisher_is_bound_to_exact_original_batch(self):
        identity = self.world.identity
        sha, digest = identity['sha'], 'a'*64
        actor = {'login':'alice','id':555,'type':'User'}
        run = dict(id=43,run_attempt=2,status='completed',conclusion='success',event='workflow_dispatch',
                   path='.github/workflows/release-recovery.yml',head_branch='main',head_sha=sha,
                   repository={'id':1306396623},head_repository={'id':1306396623},actor=actor,triggering_actor=actor)
        job = {'id':99,'name':'Resume same-batch publication'}
        proof = f"Verified recovered batch {identity['run']}/{identity['attempt']}/{sha}/{digest}/10"
        paths = {'actions/runs/43/attempts/2':run, 'collaborators/alice/permission':{'permission':'maintain','user':actor},
                 'branches/main':{'commit':{'sha':sha}},
                 'actions/runs/43/attempts/2/jobs?per_page=100&page=1':{'total_count':1,'jobs':[job]},
                 'check-runs/99/annotations?per_page=100':[{'message':proof}]}
        event = {'publication_run':43,'publication_attempt':2}
        def verify():
            return notification_recovery.publication_source(event=event, identity=identity, digest=digest,
                         release_id=10, api=lambda path:copy.deepcopy(paths[path]))
        self.assertEqual(verify()['attempt'],2)
        paths['check-runs/99/annotations?per_page=100'][0]['message'] = proof.replace('/1/', '/2/', 1)
        with self.assertRaises(ValueError): verify()
        paths['check-runs/99/annotations?per_page=100'][0]['message'] = proof
        paths['actions/runs/43/attempts/2']['path'] = '.github/workflows/untrusted.yml'
        with self.assertRaises(ValueError): verify()

    def test_safe_reconcile_then_independent_notification(self):
        self.retry(None)

    def test_retry_uses_the_original_notes_and_never_recomputes_history(self):
        self.world.identity['ref'] += '-rc.2'
        for fact in self.world.facts.values():
            fact.update(ref=self.world.identity['ref'])
        self.retry('**优化**\n- Web 提高缩放精度。')

    def retry(self, body):
        from tools.release import (batch_manifest, github_read, package_inventory, publication_notice,
            recovery_admission, recovery_payload, registry_preflight, wecom_release)
        files = {name:'a'*64 for name in package_inventory.EXPECTED | {'SHA256SUMS','release.json'}}
        class Reader:
            def __init__(self, _): pass
            def api(self, path): return {'id':10}
            def artifact(self, _): return b''
            def asset(self, _): return b''
        class Store:
            def __init__(self, *_): pass
            def claims(self, _): return list(self_history)
            def write(self, _, state): self_history.append(state)
        self_history=self.history
        payload = {'files':files}
        if body:
            payload['changelist'] = body
        with patch.dict(os.environ,self.values,clear=True), \
             patch.object(notification_recovery,'request',return_value=self.event), \
             patch.object(github_read,'GitHubRead',Reader), \
             patch.object(recovery_admission,'collect',return_value=(self.world.identity,self.world.facts)), \
             patch.object(notification_recovery.subprocess,'check_output',return_value=self.world.identity['sha']), \
             patch.object(registry_preflight,'coordinates',return_value={registry_preflight.WEB:self.world.identity['version'],registry_preflight.PROTOCOL:self.world.identity['version']}), \
             patch.object(recovery_payload,'collect',return_value=(payload,'unused')), \
             patch.object(notification_recovery,'publication_source',return_value=None), \
             patch.object(publication_notice,'verify',return_value=True), \
             patch.object(notification_status,'NotificationStatus',Store), \
             patch.object(wecom_release,'release_message',return_value='synthetic') as history, \
             patch.object(wecom_release,'send_message',side_effect=lambda *args:self.sends.append(args)):
            self.history.append('pending')
            with self.assertRaisesRegex(ValueError,'unknown'): notification_recovery.main(os.environ)
            self.assertEqual(self.sends, [])
            self.event['operation']='not-delivered'
            notification_recovery.main(os.environ)
            self.assertEqual(self.history,['pending','failure'])
            self.event['operation']='notify'
            notification_recovery.main(os.environ)
            notification_recovery.main(os.environ)
            self.assertEqual(self.history,['pending','failure','pending','success'])
            self.assertEqual(len(self.sends),1)
            if body:
                history.assert_not_called()
                self.assertTrue(self.sends[0][1].endswith('\n\n'+body))
                self.assertIn('构建号 250', self.sends[0][1])

    def test_workflow_has_no_publication_token_or_build_steps(self):
        root = Path(__file__).resolve().parents[3]
        workflow = (root/'.github/workflows/release-recovery.yml').read_text()
        job = workflow.split('  notify-only:\n',1)[1]
        self.assertIn('python3 -m tools.release.notification_recovery',job)
        self.assertIn('environment: axiom-release-notify',job)
        self.assertNotIn('contents: write',job)
        self.assertNotIn('AXIOM_NPM_TOKEN',job)
        self.assertNotIn('AXIOM_RELEASE_IDENTITY',job)
        self.assertNotIn('tools.release.auto_release',job)
