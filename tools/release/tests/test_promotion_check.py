"""Use original candidate API fixtures and real ZIP verification without a dispatch."""
import hashlib
import io
import json
import os
import subprocess
from pathlib import Path
import unittest
from unittest.mock import patch
import zipfile

from tools.release import approved_artifact, batch_manifest, candidate, candidate_npm, promote
from tools.release import promotion_check as check
from tools.release.tests import test_candidate_delivery as fixture


def zipped(files):
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w') as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    return out.getvalue()


def digest(data):
    return hashlib.sha256(data).hexdigest()


class HostedPromotion(unittest.TestCase):
    def setup_batch(self, web, *, sha=None, body=None):
        f = fixture.CandidateDelivery()
        f.setUp()
        self.f = f
        if sha:
            f.sha = sha
            f.paths['actions/runs/42/attempts/1']['head_sha'] = sha
            for job in f.paths['actions/runs/42/attempts/1/jobs?per_page=100&page=1']['jobs']:
                job['head_sha'] = sha
        self.value, jobs = f.candidate(web, body=body)
        self.user = dict(login='operator', id=123)
        self.control = sha or 'b'*40
        paths = f.paths
        paths['branches/main']['commit']['sha'] = self.control
        paths[f'compare/{f.sha}...{self.control}?per_page=1'] = dict(
            status='ahead', base_commit=dict(sha=f.sha), merge_base_commit=dict(sha=f.sha))
        if not web:
            for step in next(j for j in jobs if j['name']=='sdk / Build and verify web')['steps']:
                step['name'] = {'Seal original Web tarball':'Verify original Web tarball',
                                'Retain encrypted Web tarball':'Retain verified Web tarball'}.get(step['name'],step['name'])
        manifest = json.loads(zipfile.ZipFile(io.BytesIO(f.zip)).read(batch_manifest.NAME))
        files = {name:digest(name.encode()) for name in manifest['digests']}
        raw = (json.dumps(dict(manifest, digests=files), sort_keys=True, separators=(',',':'))+'\n').encode()
        self.blobs = {1:zipped({batch_manifest.NAME:raw})}
        for meta in paths['actions/runs/42/artifacts?per_page=100&page=1']['artifacts']:
            i = meta['id']
            if i != 1:
                role = meta['name'].split('-')[-1]
                contents = {key:key.encode() for key in approved_artifact.filenames(role,'3.1.0')}
                hashes = {k:digest(v) for k,v in contents.items()}
                ctx = candidate_npm.context(self.value.candidate, f.sha, 42, 250, 1, hashes)
                if role != 'npm':
                    ctx.update(role=role, contract=candidate.contract(role))
                self.blobs[i] = zipped({'binding.json':approved_artifact.binding(ctx), **contents})
            meta['digest'] = 'sha256:'+digest(self.blobs[i])
        if not web:
            paths['check-runs/1/annotations?per_page=100'] = [
                dict(message='Verified Web candidate SHA256 '+digest(b'mostorm-axiom-3.1.0.tgz'))]
            paths['check-runs/13/annotations?per_page=100'] = [
                dict(message='Verified protocol SHA256 '+digest(b'candidate.tgz')),
                dict(message='Verified protocol packet 6:'+digest(self.blobs[6]))]
        self.run = paths['actions/runs/501'] = dict(id=501, run_number=77, run_attempt=1, head_branch='main',
            head_sha=self.control, repository=dict(id=1306396623), head_repository=dict(id=1306396623),
            actor=self.user, triggering_actor=self.user, status='completed', conclusion='success',
            path='.github/workflows/'+check.WORKFLOW, event='workflow_dispatch')
        self.job = fixture.hosted(self.run,check.JOB,check.STEPS,802)
        paths['actions/runs/501/attempts/1/jobs?per_page=100&page=1'] = dict(total_count=1,jobs=[self.job])
        self.notes = paths['check-runs/802/annotations?per_page=100'] = []
        self.received = []

    def hosted(self):
        def read(cmd, *, stdout, stderr, check):
            i = int(cmd[-1].split('/')[-2])
            self.received.append(i)
            stdout.write(self.blobs[i])
        with patch.object(promote.subprocess,'run',side_effect=read):
            value, message = check.receipt(self.f.api, self.blobs.__getitem__, self.value.candidate,
                self.f.sha, self.control, 501, verify_packet=promote.verify_packet)
        self.notes.append(dict(message=message,annotation_level='notice'))
        return value

    def local(self):
        def manifest_only(i):
            self.assertEqual(i, 1)
            return self.blobs[i]
        return check.verify(self.f.api,manifest_only,self.user,self.value.candidate,self.f.sha,self.control,501)

    def test_direct_full_and_web_old_product_new_control(self):
        for web in (False, True):
            self.setup_batch(web)
            result = self.hosted()
            self.assertEqual(set(self.received), set(self.blobs)-{1})
            self.assertEqual(len(self.received), 1 if web else 6)
            self.assertEqual(self.local(),result)
            self.assertEqual((result.sha,result.run,result.attempt,result.build),(self.f.sha,42,1,250))
            self.blobs[2] += b'corrupt'
            with self.assertRaises(ValueError):
                self.hosted()
            self.f.paths['actions/artifacts/2']['digest'] = 'sha256:'+digest(self.blobs[2])
            with self.assertRaises(ValueError):
                self.local()

    def test_reject_wrong_host_workflow_actor_step_receipt_and_attempt(self):
        self.setup_batch(True)
        self.hosted()
        for obj, changes in ((self.run,dict(run_attempt=2,head_sha=self.f.sha,head_branch='other',
                                          event='push',path='other',conclusion='failure',actor=dict(id=7,login='x'))),
                             (self.job,dict(runner_group_name='default',labels=['self-hosted'],run_id=42)),
                             (self.job['steps'][-1], dict(conclusion='skipped')),
                             (self.f.paths['branches/main'],dict(protected=False)),
                             (self.notes[0],dict(message=check.PREFIX+'0'*64))):
            for key,value in changes.items():
                with self.subTest(key=key),patch.dict(obj,{key:value}),self.assertRaises(ValueError):
                    self.local()
        self.notes.append(self.notes[0])
        with self.assertRaises(ValueError):
            self.local()
        self.notes.clear()
        with self.assertRaises(ValueError):
            self.local()

    def test_only_manifest_is_downloaded_locally_and_only_get_retries(self):
        transient = subprocess.CalledProcessError(1, 'gh', stderr=b'EOF')
        with patch.object(promote.time, 'sleep'), patch.object(subprocess, 'check_output',
                side_effect=[transient,b'{}']) as read:
            self.assertEqual(promote.api('branches/main'), {})
            self.assertEqual(read.call_count, 2)
            self.assertTrue(all('GET' in call.args[0] for call in read.call_args_list))
        for name,size in [('axiom-42-1-web', 100), (batch_manifest.artifact_name(1), 1024**2)]:
            with patch.object(promote, 'api', return_value=dict(id=7,name=name,size_in_bytes=size)), \
                    patch.object(promote, 'read') as read, self.assertRaises(ValueError):
                promote.download(7)
            read.assert_not_called()

    def test_dispatch_once_no_fallback_to_latest_and_no_verifier_write(self):
        with patch.object(check.subprocess,'check_output',return_value='{}') as post, self.assertRaises(KeyError):
            check.dispatch(promote.REPO,'v3.1.0-rc.1','a'*40,'b'*40)
        post.assert_called_once()
        workflow = (Path(__file__).resolve().parents[3]/'.github/workflows'/check.WORKFLOW).read_text()
        verifier, writer = workflow.split('  promote:\n')
        for forbidden in ('secrets.', 'self-hosted', 'write', 'pull_request:', 'environment:'):
            self.assertNotIn(forbidden,verifier)
        self.assertIn("github.event_name != 'workflow_dispatch'", writer)
        self.assertIn("needs.verify.result == 'success'", writer)
        for label in [check.JOB,*check.STEPS,'ubuntu-24.04','persist-credentials: false','github.ref_protected']:
            self.assertIn(label,workflow)
        with patch.dict(os.environ,dict(GITHUB_SHA='a'*40,RUNNER_ENVIRONMENT='self-hosted'), clear=True), \
                self.assertRaises(ValueError):
            check.hosted()
