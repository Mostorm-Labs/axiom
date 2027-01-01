"""Offline tests. No real credentials, deployment records, uploads or messages."""
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import MagicMock, patch

from tools.release import batch_manifest, github_draft, github_read, mosapi as m, publication_notice, recovery_state
from tools.release.tests import test_parallel_policy


TAG = 'v2.10.9'
SHA = 'a' * 40


class Mirror(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / 'mosapi'
        self.root.mkdir()
        self.enterContext(patch.dict(os.environ, TAG=TAG, RUNNER_TEMP=tmp.name))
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
            self.entries.append(dict(body, id=3, sha=body['ref'], creator={'id':41898282,'login':'github-actions[bot]'}))
            return self.entries[-1]
        self.assertEqual(path, 'deployments/3/statuses')
        self.statuses.append(dict(body, id=len(self.statuses)+1, creator={'id':41898282,'login':'github-actions[bot]'}))
        return self.statuses[-1]

    def journal(self):
        return m.Journal(self.root, TAG)

    def test_fixed_journal_reuses_environment_and_rejects_conflicting_batch(self):
        other = dict(id=7, sha='b'*40, description='axiom-mosapi:v1.0.0:'+'c'*64)
        self.entries.append(other)
        journal = m.Journal(self.root, TAG, fixed=True)
        self.assertIn('environment=axiom-release-mosapi', journal.index)
        self.assertEqual(journal.identity[1], SHA)
        self.assertTrue(journal.identity[2].startswith('axiom-mosapi:'+TAG+':'))
        self.assertEqual(m.Journal(self.root,TAG,fixed=True).identity,journal.identity)
        self.entries[-1]['sha'] = 'f'*40
        with self.assertRaises(m.DeliveryError): m.Journal(self.root,TAG,fixed=True)
        self.entries[-1]['sha'] = SHA
        self.entries.append(dict(self.entries[-1],id=8))
        with self.assertRaises(m.DeliveryError): m.Journal(self.root,TAG,fixed=True)

    def test_fixed_delivery_reuses_completed_journal_without_reupload(self):
        self.deliver_twice(None)

    def test_actual_draft_webhook_and_cms_json_share_the_same_body(self):
        text = '**新增**\n- Web 支持 "画布" 缩放。\n\n**修复**\n- Android 修复预览。'
        fixture = test_parallel_policy.ParallelPolicy()
        fixture.setUp()
        identity = dict(fixture.identity, version=TAG[1:], ref='refs/tags/'+TAG+'-rc.1', changelist=text)
        data = batch_manifest.contents(identity, {'sdk.zip':'a'*64}, {'sdk.zip'})
        github = MagicMock()
        response = github.getresponse.return_value
        response.status = 201
        def created(_):
            payload = json.loads(github.request.call_args.kwargs['body'])
            return json.dumps(dict(payload, id=17)).encode()
        response.read.side_effect = created
        github_draft.GitHubDraft('fixture', connection=lambda *a, **k:github).create(identity, data)
        release = json.loads(github.request.call_args.kwargs['body'])['body']
        self.assertIn(batch_manifest.marker(data), release)
        self.assertIn('/runs/42', release)
        self.assertIn('2.10.9.250', release)
        with patch.object(m.wc.http.client, 'HTTPSConnection') as connect, \
                patch.object(m.wc, 'github_history', side_effect=AssertionError('must not refresh history')):
            response = io.BytesIO(b'{"errcode":0}')
            response.status = 200
            connect.return_value.getresponse.return_value = response
            m.wc.send_message('fixture', publication_notice.message(identity, {}))
            wecom = json.loads(connect.return_value.request.call_args.args[2])['markdown']['content']
        self.assertIn('构建号 250', wecom)
        self.assertIn('/runs/42', wecom)
        self.assertEqual(wecom.split(')\n\n', 1)[1], text)
        self.assertEqual(release.split('\n\nAxiom SDK ', 1)[0], text)
        self.release.update(id=17, body=release)
        (self.root/'automatic').write_text(json.dumps(dict(body_sha256=m.digest(release.encode()), changelist=text)))
        with patch.object(github_read, 'GitHubRead') as reader, patch.object(recovery_state, 'tag_ref'), \
                patch.object(recovery_state, 'items', return_value=self.release['assets']), \
                patch.dict(os.environ, GH_TOKEN='synthetic'):
            reader.return_value.api.return_value = self.release
            self.assertEqual(m.recheck_automatic(self.root, TAG), text)
            self.deliver_twice(text)
            self.release['body'] += 'changed'
            with self.assertRaises(m.DeliveryError):
                m.recheck_automatic(self.root, TAG)

    def deliver_twice(self, text):
        uploads, updates = [], []
        def request(path, body=None, mime=None):
            if path.startswith('updates?'):
                return {'meta':{'pagination':{'total':len(updates)}},'data':[{'id':42} for _ in updates]}
            if path == 'upload':
                uploads.append(body)
                return [{'id':len(uploads)}]
            if path == 'updates':
                updates.append(json.loads(body)['data'])
                return {'data':{'id':42}}
            payload=updates[0]
            attrs=dict(payload,products={'data':[{'id':659}]},
                       otaFiles=[dict(item,file={'data':item['file']}) for item in payload['otaFiles']])
            return {'data':{'id':42,'attributes':attrs}}
        with patch.object(m,'request',side_effect=request),patch.object(m,'recheck_automatic',return_value=text) as recheck:
            m.update(self.root,TAG,m.Journal(self.root,TAG,fixed=True),fixed=True)
            m.update(self.root,TAG,m.Journal(self.root,TAG,fixed=True),fixed=True)
            self.assertEqual((len(uploads),len(updates)),(8,1))
            self.assertEqual(recheck.call_count,4)
            url = m.wc.REPO_URL + '/releases/tag/' + TAG
            for item in updates[0]['descriptions']:
                self.assertEqual(item['content'], text + '\n\n' + url if text else url)
            if text:
                updates[0]['descriptions'][0]['content'] = 'truncated'
                with self.assertRaisesRegex(m.DeliveryError, 'description readback'):
                    m.update(self.root,TAG,m.Journal(self.root,TAG,fixed=True),fixed=True)
                self.assertEqual((len(uploads),len(updates)),(8,1))
        self.statuses[0]['creator']['id']=99
        with self.assertRaises(m.DeliveryError): m.Journal(self.root,TAG,fixed=True)

    def test_unknown_fixed_upload_never_blindly_repeats(self):
        attempts=[]
        def request(path, body=None, mime=None):
            if path.startswith('updates?'): return {'meta':{'pagination':{'total':0}},'data':[]}
            if path == 'upload':
                attempts.append(path)
                raise TimeoutError('synthetic ambiguous result')
            raise AssertionError(path)
        with patch.object(m,'request',side_effect=request),patch.object(m,'recheck_automatic',return_value=None):
            with self.assertRaises(TimeoutError): m.update(self.root,TAG,m.Journal(self.root,TAG,fixed=True),fixed=True)
            with self.assertRaises(m.DeliveryError): m.update(self.root,TAG,m.Journal(self.root,TAG,fixed=True),fixed=True)
        self.assertEqual(attempts,['upload'])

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
        m.require_new_tag('v2.10.8', legacy=False)

    def test_original_failed_run_with_successful_publisher(self):
        repo = dict(full_name=m.wc.REPO)
        run = dict(id=7, path='.github/workflows/sdk-preview-release.yml', repository=repo,
                   head_repository=repo, status='completed', conclusion='failure', event='push',
                   head_branch=TAG, head_sha=SHA, run_number=250, run_attempt=1,
                   actor=dict(login='luckievan'), triggering_actor=dict(login='luckievan'), referenced_workflows=[
                       dict(path=m.wc.REPO + '/.github/workflows/sdk-execute.yml@main', sha=SHA)])
        job = dict(name='sdk / publish', conclusion='success', steps=[
            dict(name=n, conclusion='success') for n in (m.ROUTE, 'Publish immutable release')])
        protocol = dict(name='sdk / publish-protocol', conclusion='success', run_id=7, head_sha=SHA,
                        steps=[dict(name='Publish exact verified protocol artifact', conclusion='success')])
        with patch.object(m, 'api', return_value=run), patch.object(m.wc, 'gh_json', return_value=[dict(jobs=[job, protocol])]):
            with patch.dict(protocol, conclusion='failure'), self.assertRaises(ValueError):
                m.publisher(7, TAG, SHA)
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

    def test_protocol_recovery_binds_source_and_control(self):
        repo = dict(full_name=m.wc.REPO)
        actor = dict(login='luckievan')
        control = 'b' * 40
        run = dict(id=8, run_attempt=1, path='.github/workflows/sdk-preview-release.yml', repository=repo,
                   head_repository=repo, head_sha=control, head_branch='main', event='workflow_dispatch',
                   status='completed', conclusion='success', actor=actor, triggering_actor=actor,
                   referenced_workflows=[dict(path=m.wc.REPO + '/.github/workflows/sdk-execute.yml@main', sha=control)])
        job = dict(name='sdk / publish-protocol', conclusion='success', run_id=8, head_sha=control,
                   steps=[dict(name=n, conclusion='success') for n in
                          ('Publish exact verified protocol artifact', 'Verify Protocol source 7 at ' + SHA)])
        with patch.dict(os.environ, PROTOCOL_RECEIPT='8', SOURCE_RUN='', GITHUB_SHA=control), \
                patch.object(m, 'api', return_value=run), patch.object(m.wc, 'gh_json', return_value=[dict(jobs=[job])]):
            m.protocol_receipt([], 7, SHA)
            for source, revision in [(9, SHA), (7, control)]:
                with self.assertRaises(ValueError):
                    m.protocol_receipt([], source, revision)
            with patch.dict(run, run_attempt=2), self.assertRaises(ValueError):
                m.protocol_receipt([], 7, SHA)

    def test_resume_after_readback_failure_and_reject_route_drift(self):
        uploads = []
        updates = []

        def request(path, body=None, mime=None):
            if path.startswith('updates?'):
                return dict(meta=dict(pagination=dict(total=len(updates))), data=[dict(id=42) for _ in updates])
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
            attrs = dict(payload, products=dict(data=[dict(id=659)]), otaFiles=files)
            return dict(data=dict(id=42, attributes=attrs))

        with patch.object(m, 'request', side_effect=request), patch.object(m.wc, 'send_message') as send:
            with self.assertRaises(TimeoutError):
                m.update(self.root, TAG, self.journal())
            updates[0]['type'] = 'force'
            with self.assertRaises(m.DeliveryError):
                m.update(self.root, TAG, self.journal())
            updates[0]['type'] = 'optional'
            m.main('update')
            (self.root / 'message').write_text('changed')
            with self.assertRaises(m.DeliveryError):
                m.main('notify')
            send.assert_not_called()
            (self.root / 'message').write_text('test')
            m.main('notify')
            m.main('update')
            with self.assertRaises(m.DeliveryError):
                m.main('notify')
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

    def test_partial_delivery_duplicate_and_drift(self):
        self.journal().once(m.FILES[0], lambda: 34)
        self.assertEqual(self.journal().once(m.FILES[0], lambda: self.fail('duplicate')), 34)
        self.journal().once(m.FILES[1], lambda: 35)
        self.journal().record(m.FILES[0], 'pending')
        with self.assertRaisesRegex(ValueError, 'Conflicting'):
            self.journal()
        (self.root / 'SHA256SUMS').write_text('changed')
        with self.assertRaisesRegex(ValueError, 'Changed'):
            self.journal()

    def test_wecom_rejection_then_unknown_result(self):
        self.journal().once('update', lambda: 15)
        with patch.object(m.wc, 'send_message', side_effect=[
                ValueError('WeCom rejected the release notification with errcode 42'), TimeoutError]) as send:
            with self.assertRaises(m.DeliveryError):
                m.notify(self.root, self.journal())
            with self.assertRaises(TimeoutError):
                m.notify(self.root, self.journal())
            with self.assertRaisesRegex(ValueError, 'Uncertain'):
                m.notify(self.root, self.journal())
            self.assertEqual(send.call_count, 2)

    def test_already_announced_tag_never_reaches_external_systems(self):
        with patch.object(m, 'Journal') as ledger, patch.object(m, 'request') as cms, \
                patch.object(m.wc, 'send_message') as send:
            for source in ('', '51917728750', '51931459527'):
                with patch.dict(os.environ, SOURCE_RUN=source, TAG='v2.10.8', RUNNER_TEMP=str(self.root)):
                    for command in ('verify', 'update', 'notify'):
                        with self.assertRaises(m.DeliveryError):
                            m.main(command)
            ledger.assert_not_called()
            cms.assert_not_called()
            send.assert_not_called()

    def test_cms_record_without_deployment_blocks_upload(self):
        result = dict(meta=dict(pagination=dict(total=1)), data=[dict(id=42)])
        with patch.object(m, 'request', return_value=result) as cms, self.assertRaisesRegex(m.DeliveryError, 'receipt'):
            m.update(self.root, TAG, self.journal())
        cms.assert_called_once()
        self.assertIn('publicationState=preview', cms.call_args.args[0])
        self.assertIn('659', cms.call_args.args[0])
        self.assertIn(TAG, cms.call_args.args[0])
        self.assertFalse(self.statuses)


    def test_concurrent_deployment_or_lost_claim_stops_before_write(self):
        journal = self.journal()
        self.entries.append(dict(self.entries[0], id=4))
        with self.assertRaises(ValueError):
            journal.once('wecom', lambda: self.fail('concurrent'))
        self.entries.pop()
        with patch.object(m, 'api', side_effect=lambda path, body: dict(body, id=42)), self.assertRaises(ValueError):
            journal.once('wecom', lambda: self.fail('unconfirmed'))

    def test_stale_writer_cannot_repeat(self):
        first, stale = self.journal(), self.journal()
        first.once('wecom', lambda: 1)
        with self.assertRaises(ValueError):
            stale.once('wecom', lambda: self.fail('repeat'))

class GitHubTransport(unittest.TestCase):
    def test_read_command(self):
        with patch.object(m.subprocess, 'check_output', return_value=b'{}') as read:
            m.api('actions/runs/7')
            read.assert_called_once_with(['gh', 'api', 'repos/Mostorm-Labs/axiom/actions/runs/7'])
