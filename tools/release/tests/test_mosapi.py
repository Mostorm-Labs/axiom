"""Offline tests. No real credentials, deployment records, uploads or messages."""
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release import mosapi as m


TAG = 'v2.10.9'
SHA = 'a' * 40


class Mirror(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.enterContext(patch.dict(os.environ, MOSAPI_PRODUCT_ID='659', MOSAPI_TOKEN='fake',
                                    WECOM_ROBOTS_KEY='dummy', MOSAPI_ENABLED='true',
                                    GITHUB_OUTPUT=str(self.root / 'output')))
        (self.root / 'sha').write_text(SHA)
        (self.root / 'message').write_text('test')
        sums = {}
        for name in m.FILES[:-2]:
            (self.root / name).write_text(name)
            sums[name] = m.digest(name.encode())
        manifest = dict(format='axiom-consumer-release-v1', source_revision=SHA, version=TAG[1:],
                        buildNumber=250, sdk_version='2.10.9.250', assets=sums)
        (self.root / 'release.json').write_text(json.dumps(manifest))
        (self.root / 'SHA256SUMS').write_text(''.join(f'{v}  {k}\n' for k, v in sums.items()))
        self.release = dict(tag_name=TAG, name='Axiom SDK 2.10.9.250', draft=False, prerelease=False,
                            published_at='now', author=dict(login='github-actions[bot]'), target_commitish=SHA,
                            assets=[dict(name=n, state='uploaded', size=(self.root / n).stat().st_size,
                                         digest='sha256:' + m.digest((self.root / n).read_bytes())) for n in m.FILES])
        self.entries = []
        self.statuses = []
        self.enterContext(patch.object(m, 'pages', side_effect=lambda path:
                                       self.entries if path.startswith('deployments?') else self.statuses))
        self.enterContext(patch.object(m, 'api', side_effect=self.github))

    def github(self, path, body):
        if path == 'deployments':
            self.entries.append(dict(body, id=3, sha=body['ref']))
            return self.entries[-1]
        self.assertEqual(path, 'deployments/3/statuses')
        self.statuses.append(dict(body, id=len(self.statuses)))
        return self.statuses[-1]

    def journal(self):
        return m.Journal(self.root, TAG)

    def test_identity_and_content(self):
        m.verify_files(self.root, self.release, TAG, SHA, 250)
        for override in (dict(draft=True), dict(prerelease=True), dict(tag_name='v2.10.7'),
                         dict(target_commitish='b' * 40), dict(assets=self.release['assets'][:-1])):
            with self.assertRaises(ValueError):
                m.verify_files(self.root, self.release | override, TAG, SHA, 250)
        with self.assertRaises(ValueError):
            m.verify_files(self.root, self.release, TAG, SHA, 251)
        name = m.FILES[0]
        (self.root / name).write_bytes(b'x' * len(name))
        self.release['assets'][0]['digest'] = 'sha256:' + m.digest(b'x' * len(name))
        with self.assertRaises(ValueError):
            m.verify_files(self.root, self.release, TAG, SHA, 250)

    def test_config(self):
        for token in ('abc', 'Bearer abc', 'bearer abc'):
            self.assertEqual(m.bearer(token), 'Bearer abc')
        for token in ('', 'Bearer ', 'Bearer Bearer abc', 'a\nb'):
            with self.assertRaises(ValueError):
                m.bearer(token)
        for bad in ('', '230', '562', '6590'):
            with patch.dict(os.environ, MOSAPI_PRODUCT_ID=bad), self.assertRaisesRegex(ValueError, '659'):
                m.verify(self.root, TAG)
        with self.assertRaises(ValueError):
            m.verify(self.root, 'v2.10.8')

    def test_original_failed_run_with_successful_publisher(self):
        repo = dict(full_name=m.wc.REPO)
        run = dict(id=7, path='.github/workflows/sdk-preview-release.yml', repository=repo,
                   head_repository=repo, status='completed', conclusion='failure', event='push',
                   head_branch=TAG, head_sha=SHA, run_number=250, referenced_workflows=[
                       dict(path=m.wc.REPO + '/.github/workflows/sdk-execute.yml@main')])
        job = dict(name='sdk / publish', conclusion='success', steps=[
            dict(name=n, conclusion='success') for n in (m.ROUTE, 'Publish immutable release')])
        with patch.object(m, 'api', return_value=run), patch.object(m.wc, 'gh_json', return_value=[dict(jobs=[job])]):
            self.assertEqual(m.publisher(7, TAG, SHA), 250)
            with self.assertRaises(ValueError):
                m.publisher(7, 'v2.10.7', SHA)
            for key, value in [('event', 'pull_request'), ('head_repository', dict(full_name='fork'))]:
                with patch.dict(run, {key: value}), self.assertRaises(ValueError):
                    m.publisher(7, TAG, SHA)
            job['steps'][0]['conclusion'] = 'skipped'
            self.assertIsNone(m.publisher(7, TAG, SHA))
            job['name'] = 'sdk / recover-241'
            self.assertIsNone(m.publisher(7, TAG, SHA))

    def test_resume_after_readback_failure_and_preserve_manual_changes(self):
        uploads = []
        updates = []

        def request(path, body=None, mime=None):
            if path == 'upload':
                self.assertIn(b'"folder": "562"', body)
                uploads.append(body)
                return [dict(id=len(uploads))]
            if path == 'updates':
                self.assertEqual(len(uploads), 8)
                updates.append(json.loads(body)['data'])
                return dict(data=dict(id=42))
            self.assertTrue(path.startswith('updates/42?'))
            if len(self.statuses) == 18 and not updates[0].get('edited'):
                updates[0]['edited'] = True
                raise TimeoutError
            payload = updates[0]
            files = [dict(f, file=dict(data=f['file'])) for f in payload['otaFiles']]
            attrs = dict(payload, products=dict(data=[dict(id=659)]), otaFiles=files, state='release', type='force')
            return dict(data=dict(id=42, attributes=attrs))

        with patch.object(m, 'request', side_effect=request), patch.object(m.wc, 'send_message') as send:
            with self.assertRaises(TimeoutError):
                m.update(self.root, TAG, self.journal())
            for _ in range(2):
                m.update(self.root, TAG, self.journal())
                m.notify(self.root, self.journal())
            send.assert_called_once()
        payload, = updates
        self.assertEqual((payload['state'], payload['type'], payload['version']), ('alpha', 'optional', TAG))
        self.assertEqual(payload['products']['connect'][0]['id'], 659)
        self.assertEqual([f['type'] for f in payload['otaFiles']], list(m.FILES))
        self.assertFalse(any('demo' in n or 'font' in n for n in m.FILES))
        self.assertEqual(len(uploads), 8)

    def test_ambiguous_upload_or_update_requires_reconciliation(self):
        for key in ('upload', 'update'):
            with self.assertRaises(TimeoutError):
                self.journal().once(key, lambda: (_ for _ in ()).throw(TimeoutError()))
            with self.assertRaisesRegex(ValueError, 'Uncertain'):
                self.journal().once(key, lambda: self.fail('duplicate'))
            self.journal().record(key, 'success', 29)
            self.assertEqual(self.journal().once(key, lambda: self.fail('duplicate')), 29)

    def test_wecom_rejection_then_unknown_result(self):
        self.journal().record('update', 'success', 15)
        with patch.object(m.wc, 'send_message', side_effect=[
                ValueError('WeCom rejected the release notification with errcode 42'), TimeoutError]) as send:
            with self.assertRaises(m.DeliveryError):
                m.notify(self.root, self.journal())
            with self.assertRaises(TimeoutError):
                m.notify(self.root, self.journal())
            with self.assertRaisesRegex(ValueError, 'Uncertain'):
                m.notify(self.root, self.journal())
            self.assertEqual(send.call_count, 2)

    def test_241_exclusive_manual_upload(self):
        manual = dict(UPLOAD_241='true', GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_REF='refs/heads/main',
                      SOURCE_RUN='', MOSAPI_ENABLED='')
        for tag, change in ((TAG, {}), (m.HISTORIC, {'SOURCE_RUN': '51917728750'}),
                            (m.HISTORIC, {'GITHUB_REF': 'refs/heads/foo'}),
                            (m.HISTORIC, {'GITHUB_EVENT_NAME': 'workflow_run'})):
            with patch.dict(os.environ, manual | change), self.assertRaises(m.DeliveryError):
                m.verify(self.root, tag)
        with patch.dict(os.environ, manual), patch.object(m.wc, 'tag_revision', return_value=m.REVISION_241), \
                patch.object(m, 'api', side_effect=[dict(body=m.wc.REPO_URL + '/actions/runs/51917728750'),
                                                   dict(sha=m.REVISION_241)]), \
                patch.object(m, 'publisher', return_value=241) as publish, patch.object(m.subprocess, 'run'), \
                patch.object(m, 'verify_files'), patch.object(m.wc, 'release_message') as message:
            m.verify(self.root / 'probe', m.HISTORIC)
            publish.assert_called_once_with(51917728750, m.HISTORIC, m.REVISION_241)
            message.assert_not_called()
        with patch.dict(os.environ, TAG=m.HISTORIC, RUNNER_TEMP=str(self.root)), self.assertRaises(m.DeliveryError):
            m.main('notify')
        with self.assertRaisesRegex(m.DeliveryError, 'manifests changed'):
            m.verify_files(self.root, self.release, m.HISTORIC, m.REVISION_241, 241)

    def test_241_uploads_once_without_notification_output(self):
        def readback(path, body=None, mime=None):
            if path == 'updates':
                self.payload = json.loads(body)['data']
                return dict(data=dict(id=11))
            attrs = dict(self.payload, products=dict(data=[dict(id=659)]),
                         otaFiles=[dict(f, file=dict(data=f['file'])) for f in self.payload['otaFiles']])
            return dict(data=dict(id=11, attributes=attrs))

        with patch.object(m, 'upload', side_effect=range(1, 9)) as upload, \
                patch.object(m, 'request', side_effect=readback) as request, patch.object(m, 'output') as output:
            for _ in range(2):
                m.update(self.root, m.HISTORIC, self.journal())
            self.assertEqual(upload.call_count, 8)
            self.assertEqual([c.args[0] for c in request.call_args_list].count('updates'), 1)
            self.assertEqual(self.payload['version'], m.HISTORIC)
            output.assert_not_called()

    def test_241_requires_recovery_and_sent_notice(self):
        repo = dict(full_name=m.wc.REPO)
        run = dict(id=51917728750, path='.github/workflows/sdk-preview-release.yml', repository=repo,
                   head_repository=repo, status='completed', conclusion='failure', event='push', run_attempt=1,
                   head_branch=m.HISTORIC, head_sha=m.REVISION_241, run_number=241, referenced_workflows=[
                       dict(path=m.wc.REPO + '/.github/workflows/sdk-execute.yml@main')])
        job = dict(name='sdk / publish', conclusion='success',
                   steps=[dict(name='Publish immutable release', conclusion='success')])
        with patch.object(m, 'api', return_value=run), patch.object(m.wc, 'gh_json', return_value=[dict(jobs=[job])]), \
                patch.object(m, 'confirm_history') as proof:
            self.assertEqual(m.publisher(run['id'], m.HISTORIC, m.REVISION_241), 241)
            self.assertEqual([call.args[0] for call in proof.call_args_list], [51931459527, 51938727919])
            proof.side_effect = [None, m.DeliveryError('unverified')]
            with self.assertRaises(m.DeliveryError):
                m.publisher(run['id'], m.HISTORIC, m.REVISION_241)


class GitHubTransport(unittest.TestCase):
    def test_read_command(self):
        with patch.object(m.subprocess, 'check_output', return_value=b'{}') as read:
            m.api('actions/runs/7')
            read.assert_called_once_with(['gh', 'api', 'repos/Mostorm-Labs/axiom/actions/runs/7'])
