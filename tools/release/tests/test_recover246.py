"""Offline authorities and fake payloads only. No release credentials or decryption."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.release import recover246 as r, release_assets as a


class Creation(unittest.TestCase):
    def test_lag_and_lost_response(self):
        for response in (42, TimeoutError()):
            with self.subTest(response=response), tempfile.TemporaryDirectory() as tmp, \
                    patch.object(a, 'write', side_effect=[response]) as write, \
                    patch.object(a.time, 'sleep'), patch.object(a, 'read', side_effect=[
                        None, subprocess.CalledProcessError(1, 'gh'), None,
                        dict(draft=False, id=42, assets=[])]) as read:
                a.complete(Path(tmp), {})
                write.assert_called_once_with('create')
                self.assertEqual(read.call_args.args, (42 if response == 42 else None,))

    def test_missing_stops_across_invocations(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(a, 'write', return_value=42) as write, \
                patch.object(a.time, 'sleep'), patch.object(a, 'read', return_value=None):
            for _ in range(2):
                with self.assertRaises(ValueError):
                    a.complete(Path(tmp), {})
            write.assert_called_once()


class Recovery(unittest.TestCase):
    def setUp(self):
        self.enterContext(patch.object(r.time, 'sleep'))
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.enterContext(patch.object(r, 'root', return_value=self.folder))
        self.asset = 'axiom-sdk-windows.zip'
        (self.folder / self.asset).write_bytes(b'fixture')
        self.enterContext(patch.dict(r.FILES, {self.asset: r.sha('fixture')}))
        self.item = dict(draft=True, assets=[], id=r.DRAFT, name='Axiom SDK 2.10.12.246',
                         tag_name=r.TAG, prerelease=False, target_commitish=r.SHA,
                         author=dict(login='github-actions[bot]'), body='notes')
        self.enterContext(patch.dict(r.PIN, notes=r.sha('notes')))
        self.api = self.enterContext(patch.object(r, 'api', return_value=self.item))
        self.upload = self.enterContext(patch.object(r, 'upload'))

    def asset_data(self, name):
        return dict(name=name, state='uploaded', size=7, digest='sha256:' + r.FILES[name])

    def test_upload_lost_then_reenter_and_conflict(self):
        def lost(path):
            self.item['assets'].append(self.asset_data(path.name))
            raise TimeoutError
        self.upload.side_effect = lost
        r.reconcile(self.asset, [])
        r.reconcile(self.asset, ['Recover asset ' + self.asset])
        self.upload.assert_called_once()
        self.item['assets'][0]['digest'] = 'sha256:' + '0'*64
        with self.assertRaises(ValueError):
            r.reconcile(self.asset, [])

    def test_uncertain_write_not_repeated(self):
        self.upload.side_effect = TimeoutError
        for claims in ([], ['Recover asset ' + self.asset]):
            with self.assertRaises(ValueError):
                r.reconcile(self.asset, claims)
        self.upload.assert_called_once()

    def test_foreign_incomplete_and_duplicate(self):
        for change in (dict(draft=False), dict(target_commitish='f'*40), dict(id=1),
                       dict(body='other'), dict(assets=[self.asset_data(self.asset)]*2)):
            with patch.dict(self.item, change), self.assertRaises(ValueError):
                r.reconcile(self.asset, [])
        with self.assertRaises(ValueError):
            r.reconcile('public', [])
        with self.assertRaises(ValueError):
            r.reconcile('../other', [])
        self.upload.assert_not_called()

    def test_promotion_reentry(self):
        self.item['assets'] = [self.asset_data(name) for name in r.FILES]
        with patch.object(r.local_delivery, 'verify_draft'), patch.object(r.subprocess, 'run') as write:
            with self.assertRaises(ValueError):
                r.reconcile('public', ['Recover GitHub 246'])
            write.side_effect = lambda *a, **k: self.item.update(draft=False)
            r.reconcile('public', [])
            r.reconcile('public', ['Recover GitHub 246'])
            write.assert_called_once()

    def test_protocol_needs_public_and_previous_missing_stops(self):
        with patch.object(r.protocol_registry, 'publish_exact') as publish:
            with self.assertRaises(ValueError):
                r.protocol([])
            with patch.object(r.protocol_registry, 'get_json', return_value=None), self.assertRaises(ValueError):
                r.protocol_state(['Recover Protocol 246'])
            self.item.update(draft=False, assets=[self.asset_data(n) for n in r.FILES])
            with patch.object(r, 'verify_protocol'), patch.object(r, 'verify_web'), \
                    patch.object(r, 'protocol_state', return_value=True):
                r.protocol([])
            publish.assert_not_called()

    def test_producer_boundary(self):
        for role in ('apple', 'windows'):
            job = dict(id=r.PIN['packets'][role]['job'], name='sdk / '+r.ROLE_NAMES[role],
                       runner_id=1, conclusion='success', steps=[dict(name=n, conclusion='success') for n in (
                           'Retain only the sealed release packet','Check removal on this hosted producer even on cancellation')])
            notes = ['Verified '+n+' SHA256 '+d for n,d in r.context(role)['digests'].items()]
            foreign = 'Verified axiom-sdk-windows.zip SHA256 ' + 'f'*64
            r.producer(role, job, notes + ([foreign] if role == 'apple' else []))
            with self.assertRaises(ValueError):
                r.producer(role, job, notes + [notes[0]])
            with self.assertRaises(ValueError):
                r.producer(role, dict(job, id=42), notes)
            if role == 'windows':
                with self.assertRaises(ValueError):
                    r.producer(role, job, notes + [foreign])

    def test_dispatch_and_double_receipt(self):
        actor = dict(login='luckievan', id=136231429)
        repo = dict(id=r.RID)
        run = dict(id=900, repository=repo, head_repository=repo, path=r.ENTRY, head_sha=r.SHA,
                   head_branch=r.TAG, run_attempt=1, actor=actor, triggering_actor=actor,
                   event='workflow_dispatch', conclusion='success',
                   referenced_workflows=[dict(path=r.EXECUTOR, sha='control')])
        for change in (dict(run_attempt=2),dict(event='push'),dict(head_sha='a'*40),
                       dict(actor=dict(actor,id=1)),dict(referenced_workflows=[])):
            with self.assertRaises(ValueError):
                r.execution(dict(run,**change),'control','workflow_dispatch')
        receipts = ['Verify original 52130757805 and restore 246', 'Verify Web 246', 'Recover GitHub 246',
                    'Recover Protocol 246', 'Remove recovery workspace']
        for omit in (None, 'Recover GitHub 246','Recover Protocol 246'):
            self.api.side_effect = [run,dict(commit=dict(sha='control')),dict(object=dict(sha=r.OBJECT))]
            job = dict(name=r.JOB, runner_id=42, conclusion='success',
                       steps=[dict(name=n,conclusion='success') for n in receipts if n!=omit])
            with patch.object(r, 'jobs', return_value=[job]), patch.object(r,'exact_release',return_value=({'draft':False},set())):
                if omit:
                    with self.assertRaises(ValueError):
                        r.downstream(900,'control')
                else:
                    self.assertEqual(r.downstream(900,'control'),246)

    def test_replay_and_unprotected_ref(self):
        with self.assertRaises(ValueError):
            r.downstream(r.RUN, 'control')
        with patch.dict(os.environ, GITHUB_WORKFLOW_REF=r.REPO+'/'+r.ENTRY+'@'+r.REF, GITHUB_REPOSITORY_ID=str(r.RID), GITHUB_SHA=r.SHA,
                        GITHUB_REF=r.REF, GITHUB_REF_PROTECTED='false'), self.assertRaises(ValueError):
            r.guard()

    def test_history_and_replay(self):
        with patch.dict(os.environ, CONTROL='control'), patch.object(r,'execution'), patch.object(r,'jobs') as listing:
            current = 44
            old = dict(id=43,status='completed',conclusion='failure')
            self.api.return_value = dict(total_count=3,workflow_runs=[dict(id=r.RUN),old,dict(id=current)])
            workflow = Path(r.__file__).parents[2] / '.github/workflows/sdk-execute.yml'
            names = [line.split('name: ')[1] for line in workflow.read_text().splitlines()
                     if line.startswith('      - name: Recover ')]
            self.assertEqual(len(names), 13)
            history = [dict(name=n, status='completed', conclusion='skipped') for n in names]
            job = dict(name=r.JOB, status='completed', conclusion='cancelled', steps=history)
            listing.return_value = [dict(name='other', steps=[]), job]
            old['conclusion'] = 'cancelled'
            with patch.dict(self.api.return_value, total_count=2, workflow_runs=[dict(id=r.RUN),dict(id=current)]):
                self.assertEqual(r.previous_claims(current), set())
                listing.assert_not_called()
            self.assertEqual(r.previous_claims(current), set())
            for change in (dict(status='in_progress'), dict(conclusion=None), dict(conclusion='unknown')):
                with self.subTest(change=change), patch.dict(history[0], change), self.assertRaises(ValueError):
                    r.previous_claims(current)
            for bad in ([], history[:-1], history + history[:1], history[:-1] + history[:1]):
                with self.subTest(count=len(bad)), patch.dict(job, steps=bad), self.assertRaises(ValueError):
                    r.previous_claims(current)
            with patch.dict(job, status='queued'), self.assertRaises(ValueError):
                r.previous_claims(current)
            with patch.object(r, 'jobs', return_value=[job, job]), self.assertRaises(ValueError):
                r.previous_claims(current)
            asset = 'Recover asset ' + self.asset
            mixed = {asset: 'success', 'Recover GitHub 246': 'failure', 'Recover Protocol 246': 'cancelled'}
            for step in history:
                step['conclusion'] = mixed.get(step['name'], 'skipped')
            claims = r.previous_claims(current)
            self.assertEqual(claims, set(mixed))
            with patch.object(r, 'api', return_value=self.item):
                with self.assertRaises(ValueError):
                    r.reconcile(self.asset, claims)
                self.item['assets'].append(self.asset_data(self.asset))
                r.reconcile(self.asset, claims)
            self.upload.assert_not_called()
            old['conclusion'] = 'success'
            with self.assertRaises(ValueError):
                r.previous_claims(current)

    def test_wrong_receipt_before_signature_or_unpack(self):
        self.api.return_value = dict(sha=r.OBJECT, tag=r.TAG, object=dict(sha=r.SHA), message='fixture')
        with patch.object(r.subprocess, 'run') as sign, self.assertRaises(ValueError):
            r.signed_source({})
        sign.assert_not_called()
        with patch.object(r, 'admit', side_effect=ValueError), patch.object(r.exchange,'restore_packet') as unpack, \
                self.assertRaises(ValueError):
            r.restore()
        unpack.assert_not_called()

    def test_sealed_roles_are_disjoint_and_exhaustive(self):
        names = []
        for role in r.PIN['packets']:
            ctx = r.context(role)
            self.assertEqual((ctx['sha'],ctx['run'],ctx['build'],ctx['attempt']),(r.SHA,str(r.RUN),'246',1))
            names.extend(ctx['digests'])
        self.assertCountEqual(names,[*r.FILES,'candidate.tgz'])

    def test_protocol_write_then_verify_or_stop(self):
        self.item.update(draft=False, assets=[self.asset_data(n) for n in r.FILES])
        with patch.object(r, 'verify_protocol',return_value='fixture'), patch.object(r,'verify_web'), \
                patch.object(r.protocol_registry,'publish_exact') as publish:
            with patch.object(r,'protocol_state',side_effect=[False,True]):
                r.protocol([])
            publish.assert_called_once_with('fixture','2.10.12','latest')
            publish.reset_mock()
            with patch.object(r,'protocol_state',side_effect=[False,False]), self.assertRaises(ValueError):
                r.protocol([])
            publish.assert_called_once()
