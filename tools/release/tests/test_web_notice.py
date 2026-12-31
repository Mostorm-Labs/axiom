"""Offline verification: no test calls an actual webhook or registry."""
import copy
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.release import web_notice as n, wecom_release


class Store:
    def __init__(self): self.records = []
    def claims(self, name): return self.records.copy()
    def write(self, name, value): self.records.append(value)


class Notice(unittest.TestCase):
    def setUp(self):
        self.sha = 'a' * 40
        self.identity = dict(run=123, sha=self.sha, build=45, version='3.1.0')
        self.run = dict(id=123, run_attempt=1, path=n.web_formal.WORKFLOW, event='workflow_dispatch',
            head_branch='main', head_sha=self.sha, run_number=45, status='completed', conclusion='failure',
            repository={'id':1306396623}, head_repository={'id':1306396623},
            actor={'login':'luckievan', 'id':555}, triggering_actor={'login':'luckievan', 'id':555})
        common = dict(run_id=123, run_attempt=1, head_sha=self.sha)
        self.publisher = dict(common, id=1, name=n.PUBLISH_JOB, status='completed', conclusion='success',
            runner_id=42, steps=[dict(name=n.PUBLISH_STEP, status='completed', conclusion='success')])
        self.notice = dict(common, id=2, name=n.NOTICE_JOB)

    def publication(self, run=None, jobs=None, recovery=True):
        def api(path):
            if path == 'actions/runs/123': return copy.deepcopy(run or self.run)
            if path == 'branches/main': return {'commit':{'sha':self.sha}}
            if path.startswith('actions/runs/123/attempts/1/jobs?'):
                data = jobs if jobs is not None else [self.publisher, self.notice]
                return {'total_count':len(data), 'jobs':copy.deepcopy(data)}
            raise AssertionError(path)
        with patch.object(n.version_release, 'maintainer'), patch.object(subprocess, 'check_output',
                return_value=json.dumps({'version':'3.1.0', 'buildNumber':0}).encode()):
            return n.publication('123', api, recovery=recovery)

    def test_published_scope_and_source_gates(self):
        self.assertEqual(self.publication(), self.identity)
        for field, value in [('conclusion','cancelled'), ('head_branch','topic'), ('event','pull_request'),
                             ('run_attempt',2), ('status','in_progress')]:
            run = dict(self.run, **{field:value})
            with self.subTest(field=field), self.assertRaises(ValueError): self.publication(run=run)
        for field, value in [('conclusion','failure'), ('status','in_progress'), ('head_sha','b'*40)]:
            publisher = dict(self.publisher, **{field:value})
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.publication(jobs=[publisher, self.notice])
        publisher = copy.deepcopy(self.publisher)
        publisher['steps'][0]['conclusion'] = 'failure'
        with self.assertRaises(ValueError): self.publication(jobs=[publisher, self.notice])
        with self.assertRaises(ValueError): self.publication(jobs=[self.publisher])
        self.assertEqual(self.publication(run=dict(self.run, status='in_progress'), recovery=False), self.identity)

    def test_message_is_web_only(self):
        msg = n.message(self.identity)
        for item in ('仅 Web', '3.1.0', '45', 'npm install @mostorm/axiom@3.1.0', '/actions/runs/123'):
            self.assertIn(item, msg)
        for item in ('Protocol', 'Windows', 'Android', 'iOS'): self.assertNotIn(item, msg)

    def test_once_rejection_and_unknown_reconciliation(self):
        store, sent = Store(), []
        def send(): sent.append(1)
        self.assertEqual(n.deliver(self.identity, store, 'notify', send), 'sent')
        self.assertEqual(n.deliver(self.identity, store, 'notify', send), 'already-sent')
        self.assertEqual(sent, [1])
        store = Store()
        def rejected(): raise wecom_release.WeComRejected('fixture')
        with self.assertRaises(wecom_release.WeComRejected): n.deliver(self.identity, store, 'notify', rejected)
        self.assertEqual(store.records, ['pending', 'failure'])
        self.assertEqual(n.deliver(self.identity, store, 'notify', send), 'sent')
        store = Store()
        def unknown(): raise TimeoutError()
        with self.assertRaises(TimeoutError): n.deliver(self.identity, store, 'notify', unknown)
        with self.assertRaises(ValueError): n.deliver(self.identity, store, 'notify', send)
        self.assertEqual(n.deliver(self.identity, store, 'not-delivered', send), 'not-delivered')
        self.assertEqual(n.deliver(self.identity, store, 'notify', send), 'sent')
        store = Store()
        store.records = ['pending']
        self.assertEqual(n.deliver(self.identity, store, 'delivered', send), 'delivered')
        self.assertEqual(n.deliver(self.identity, store, 'notify', send), 'already-sent')

    def test_entry_sends_only_after_publication_verification(self):
        with tempfile.TemporaryDirectory() as folder:
            event = Path(folder) / 'event.json'
            event.write_text(json.dumps({'inputs':{'source_run':'123', 'operation':'notify'}}))
            env = dict(GITHUB_JOB='notify-only', GITHUB_EVENT_PATH=str(event), GITHUB_REPOSITORY=n.web_formal.REPO,
                GITHUB_REPOSITORY_ID='1306396623', GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_REF='refs/heads/main',
                GITHUB_REF_PROTECTED='true', GITHUB_ACTOR='luckievan', GITHUB_TRIGGERING_ACTOR='luckievan',
                GITHUB_SHA=self.sha, GITHUB_WORKFLOW_SHA=self.sha, CONTROL_SHA=self.sha,
                GITHUB_WORKFLOW_REF=n.web_formal.REPO+'/.github/workflows/web-notification-recovery.yml@refs/heads/main',
                CONTROL_REF=n.web_formal.REPO+'/.github/workflows/web-notification-recovery.yml@refs/heads/main',
                RUNNER_ENVIRONMENT='github-hosted', RUNNER_OS='Linux', RUNNER_ARCH='X64',
                GITHUB_RUN_ATTEMPT='1', GH_TOKEN='fixture', WECOM_ROBOTS_KEY='fixture')
            store = Store()
            with patch.object(n.github_read, 'GitHubRead') as reader, \
                 patch.object(n.tag_admission, 'protected_environment'), \
                 patch.object(n, 'publication', return_value=self.identity) as publication, \
                 patch.object(n.notification_status, 'NotificationStatus', return_value=store), \
                 patch.object(n.wecom_release, 'send_message') as send:
                reader.return_value.api.return_value = {}
                n.main(env)
                publication.assert_called_once()
                send.assert_called_once()
                n.main(env)
                send.assert_called_once()
                publication.side_effect = ValueError('failed readback')
                with self.assertRaises(ValueError): n.main(env)
                send.assert_called_once()
                for changes in ({'GITHUB_REF':'refs/heads/topic'}, {'GITHUB_EVENT_NAME':'pull_request'},
                                {'GITHUB_TRIGGERING_ACTOR':'someone'}, {'GITHUB_RUN_ATTEMPT':'2'}):
                    with self.subTest(changes=changes), self.assertRaises(ValueError): n.main(env | changes)
                send.assert_called_once()


if __name__ == '__main__': unittest.main()
