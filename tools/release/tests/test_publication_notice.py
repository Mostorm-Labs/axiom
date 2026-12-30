import copy
import hashlib
import os
from pathlib import Path
import unittest
from unittest.mock import patch

from tools.release import publication_notice
from tools.release.tests import test_auto_github as _fixture_test_auto_github


class PublicationNoticeTests(unittest.TestCase):
    def setUp(self):
        fixture = _fixture_test_auto_github.AutoGitHub()
        fixture.setUp()
        self.addCleanup(fixture.doCleanups)
        fixture.publish()
        self.world = fixture.world
        self.publisher = dict(id=999, name=publication_notice.JOB, run_id=42, run_attempt=1,
            head_sha=self.world.identity['sha'], status='completed', conclusion='success', runner_id=123,
            steps=[dict(name=publication_notice.STEP, status='completed', conclusion='success')])

    def verify(self, **changes):
        def api(path):
            value = self.world.api(path)
            if path.endswith('/attempts/1/jobs?per_page=100&page=1'):
                value['jobs'].append(copy.deepcopy(self.publisher))
                value['total_count'] = len(value['jobs'])
            return value
        args = dict(identity=self.world.identity, facts=self.world.facts, files=self.world.digests,
            release_id=10, manifest_digest=hashlib.sha256(self.world.manifest).hexdigest(), api=api,
            artifact_bytes=lambda _:self.world.archive, asset_bytes=lambda _:self.world.manifest)
        return publication_notice.verify(**(args | changes))

    def test_published_batch_and_completed_publisher_are_required(self):
        self.assertTrue(self.verify())
        for changes in ({'release_id':11}, {'manifest_digest':'f'*64}):
            with self.subTest(changes=changes), self.assertRaises(ValueError): self.verify(**changes)
        self.publisher['steps'][0]['conclusion'] = 'failure'
        with self.assertRaises(ValueError): self.verify()
        self.publisher['steps'][0]['conclusion'] = 'success'
        self.world.draft = True
        with self.assertRaises(ValueError): self.verify()

    def test_notification_job_has_isolated_permissions_and_publication_gate(self):
        root = Path(publication_notice.__file__).resolve().parents[2]
        workflow = (root/'.github/workflows/sdk-preview-release.yml').read_text()
        job = workflow.split('  notify-auto:\n',1)[1].split('  preview-source:\n',1)[0]
        for part in ("github.event_name == 'push'", "needs.publish-auto.result == 'success'",
                     'environment: axiom-release-notify', 'statuses: write', 'contents: read',
                     'python3 -m tools.release.publication_notice'):
            self.assertIn(part, job)
        self.assertLess(job.index('Recheck notification source and same-run results'), job.index('secrets.WECOM_ROBOTS_KEY'))
        self.assertNotIn('AXIOM_NPM_TOKEN', job)

    def test_recovery_notification_requires_completed_recovery_job(self):
        source = dict(run=43, attempt=1, sha='f'*40, job='Resume same-batch publication',
                      step='Resume and read back the exact original batch')
        job = dict(id=1000, name=source['job'], run_id=43, run_attempt=1, head_sha=source['sha'],
                   status='completed', conclusion='success', runner_id=123,
                   steps=[dict(name=source['step'], status='completed', conclusion='success')])
        def api(path):
            if path == 'actions/runs/43/attempts/1/jobs?per_page=100&page=1':
                return {'total_count':1, 'jobs':[job]}
            return self.world.api(path)
        self.assertTrue(self.verify(api=api, publisher=source))
        job['conclusion'] = 'failure'
        with self.assertRaises(ValueError): self.verify(api=api, publisher=source)

    def test_notification_render_has_no_webhook_key(self):
        from tools.release import github_read, notification_guard, notification_status, round_evidence, trusted_run, wecom_release
        env = {'GITHUB_JOB':'notify-auto', 'AXIOM_AUTO_NOTIFY':'true', 'GH_TOKEN':'synthetic',
               'WECOM_ROBOTS_KEY':'fixture', 'DELIVERY_FILES':'{"files":{}}', 'RELEASE_ID':'10',
               'MANIFEST_DIGEST':'a'*64}
        def render(values):
            self.assertNotIn('WECOM_ROBOTS_KEY', values)
            self.assertNotIn('WECOM_ROBOTS_KEY', os.environ)
            return 'release'
        with patch.dict(os.environ, env, clear=True), \
                patch.object(trusted_run, 'event_from_environment', return_value={}), \
                patch.object(trusted_run, 'admit'), patch.object(github_read, 'GitHubRead'), \
                patch.object(round_evidence, 'collect', return_value=(self.world.identity,self.world.facts)), \
                patch.object(notification_status, 'NotificationStatus'), \
                patch.object(wecom_release, 'release_message', side_effect=render), \
                patch.object(notification_guard, 'send_once', return_value='sent'):
            publication_notice.main(os.environ)
            self.assertEqual(os.environ['WECOM_ROBOTS_KEY'], 'fixture')
