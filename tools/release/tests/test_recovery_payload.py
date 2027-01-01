import copy
import hashlib
import io
import unittest
import zipfile

from tools.release import batch_manifest, recovery_payload
from tools.release.tests import test_auto_github as _fixture_test_auto_github


class RecoveryPayloadTests(unittest.TestCase):
    def setUp(self):
        fixture = _fixture_test_auto_github.AutoGitHub()
        fixture.setUp()
        self.addCleanup(fixture.doCleanups)
        self.world = fixture.world
        self.jobs = copy.deepcopy(self.world.fixture.jobs)
        web = next(job for job in self.jobs if job['name'] == 'sdk / Build and verify web')
        self.web_job_id = web['id']
        source = dict(id=42, head_sha=self.world.identity['sha'], repository_id=1306396623,
                      head_repository_id=1306396623)
        self.artifacts = {}
        for number, role in enumerate(('web','windows','apple','metadata','protocol'), 100):
            self.artifacts[number] = dict(id=number, name=f'axiom-42-1-{role}', expired=False,
                                          digest='sha256:'+'d'*64, workflow_run=source)
        self.artifacts[7] = self.world.artifact | {'name':batch_manifest.artifact_name(1)}
        self.notes = [{'message':'Verified axiom-mcp.tgz SHA256 '+'e'*64}]

    def collect(self, include_mcp=False):
        def api(path):
            if path == 'actions/runs/42/artifacts?per_page=100&page=1':
                return {'total_count':len(self.artifacts), 'artifacts':list(self.artifacts.values())}
            if path.startswith('actions/artifacts/'):
                return copy.deepcopy(self.artifacts[int(path.rsplit('/',1)[1])])
            if path == 'actions/runs/42/attempts/1/jobs?per_page=100&page=1':
                return {'total_count':len(self.jobs), 'jobs':self.jobs}
            if path == f'check-runs/{self.web_job_id}/annotations?per_page=100':
                return self.notes
            raise ValueError('Unexpected fake API path')
        return recovery_payload.collect(identity=self.world.identity, facts=self.world.facts,
            include_mcp=include_mcp, api=api, artifact_bytes=lambda _:self.world.archive)

    def test_recovers_only_original_refs_and_authenticated_digests(self):
        payload, metadata = self.collect()
        self.assertEqual(payload['files'], self.world.digests)
        self.assertTrue(payload['artifacts']['web'].startswith('100:'))
        self.assertTrue(metadata.startswith('103:'))
        self.assertEqual(self.collect(include_mcp=True)[0]['files']['axiom-mcp.tgz'], 'e'*64)

    def test_recovered_text_is_taken_from_verified_original_bytes(self):
        world = self.world
        world.identity['ref'] += '-rc.1'
        for fact in world.facts.values():
            fact.update(ref=world.identity['ref'])
        body = '**新增**\n- Web 支持画布缩放。'
        original = dict(world.identity, changelist=body)
        data = batch_manifest.contents(original, world.digests, set(world.digests))
        def pack(contents):
            out = io.BytesIO()
            with zipfile.ZipFile(out, 'w') as archive:
                archive.writestr(batch_manifest.NAME, contents)
            return out.getvalue()
        world.archive = pack(data)
        self.artifacts[7]['digest'] = 'sha256:' + hashlib.sha256(world.archive).hexdigest()
        payload, _ = self.collect()
        self.assertEqual(payload['changelist'], body)
        self.assertEqual(batch_manifest.with_notes(world.identity, payload), original)
        self.assertNotIn('changelist', world.identity)
        world.archive = pack(data.replace(b'Web', b'APP'))
        with self.assertRaises(ValueError):
            self.collect()

    def test_missing_expired_cross_attempt_and_ambiguous_mcp_fail(self):
        for number, change in ((100, {'expired':True}), (101, {'name':'axiom-42-2-windows'}),
                               (7, {'digest':'sha256:'+'a'*64})):
            saved = copy.deepcopy(self.artifacts[number])
            self.artifacts[number].update(change)
            with self.subTest(number=number), self.assertRaises(ValueError): self.collect()
            self.artifacts[number] = saved
        self.notes.append(dict(self.notes[0]))
        with self.assertRaises(ValueError): self.collect(include_mcp=True)

    def test_expired_protocol_or_manifest_reports_original_batch_unavailable(self):
        for number in (7, 104):
            self.artifacts[number]['expired'] = True
            with self.subTest(number=number), self.assertRaises(recovery_payload.RecoveryUnavailable): self.collect()
            self.artifacts[number]['expired'] = False
