"""Cross-module recovery rehearsal with an entirely in-memory GitHub transport."""
import copy
import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest
import zipfile

from tools.release import batch_manifest, draft_start, github_draft, github_upload, recovery_state, round_evidence, upload_resume
from tools.release.tests import test_round_evidence as _fixture_test_round_evidence


class InMemoryGitHub:
    def __init__(self, root):
        self.root = root
        self.fixture = _fixture_test_round_evidence.RoundEvidence()
        self.fixture.setUp()
        self.identity = self.fixture.identity
        self.facts = round_evidence.validate(identity=self.identity, run=self.fixture.run,
                                             jobs=self.fixture.jobs, total_count=len(self.fixture.jobs))
        self.files = {'sdk.zip': b'sdk bytes', 'demo.zip': b'demo bytes'}
        self.digests = {name:hashlib.sha256(data).hexdigest() for name,data in self.files.items()}
        for name, data in self.files.items():
            (root/name).write_bytes(data)
        self.manifest = batch_manifest.contents(self.identity, self.digests, set(self.digests))
        (root/batch_manifest.NAME).write_bytes(self.manifest)
        buffer = io.BytesIO()
        with zipfile.ZipFile(buffer, 'w') as archive:
            archive.writestr(batch_manifest.NAME, self.manifest)
        self.archive = buffer.getvalue()
        self.artifact = dict(id=7, name=batch_manifest.artifact_name(1), expired=False,
                             digest='sha256:' + hashlib.sha256(self.archive).hexdigest(),
                             workflow_run=dict(id=42, head_sha='a'*40, repository_id=1306396623,
                                               head_repository_id=1306396623))
        self.assets = [dict(id=15, name=batch_manifest.NAME, state='uploaded', size=len(self.manifest),
                            digest='sha256:' + hashlib.sha256(self.manifest).hexdigest())]
        self.tag_sha = 'a'*40
        self.draft = True
        self.present = True
        self.operations = []
        self.timeout_once = False
        self.move_after_upload = False

    def api(self, path):
        job = next(job for job in self.fixture.jobs if job['name'] == 'sdk / verify-release')
        values = {
            'git/ref/tags/v3.1.0': {'object': {'type':'tag', 'sha':'e'*40}},
            'git/tags/'+'e'*40: {'tag':'v3.1.0', 'object':{'type':'commit', 'sha':self.tag_sha}},
            'releases?per_page=100&page=1': ([{'id':10, 'tag_name':'v3.1.0', 'draft':self.draft,
                'name':'Axiom SDK 3.1.0.250',
                'target_commitish':'a'*40, 'prerelease':False,
                'author':{'login':'github-actions[bot]','id':41898282},
                'body':batch_manifest.release_body(self.identity, self.manifest)}] if self.present else []),
            'releases/10/assets?per_page=100&page=1': self.assets,
            'actions/runs/42/attempts/1/jobs?per_page=100&page=1': {'total_count':1, 'jobs':[job]},
            'actions/runs/42/artifacts?per_page=100&page=1': {'total_count':1, 'artifacts':[{'id':7, 'name':batch_manifest.artifact_name(1)}]},
            'actions/artifacts/7': self.artifact,
        }
        return copy.deepcopy(values[path])

    def state(self):
        return recovery_state.collect(identity=self.identity, facts=self.facts, digests=self.digests,
            expected=set(self.digests), api=self.api, artifact_bytes=lambda _:self.archive,
            asset_bytes=lambda _:self.manifest)

    def connect(self, host, timeout):
        world = self
        class Connection:
            def request(self, method, path, body, headers):
                world.operations.append((host, method, path))
                if host == 'uploads.github.com' and method == 'POST':
                    name = path.split('?name=')[1]
                    if name in [item['name'] for item in world.assets]:
                        self.status, self.payload = 422, {}
                        return
                    data = body.read()
                    world.assets.append(dict(id=20+len(world.assets), name=name, state='uploaded', size=len(data),
                                             digest='sha256:'+hashlib.sha256(data).hexdigest()))
                    self.status, self.payload = 201, {'id':world.assets[-1]['id'], 'name':name, 'state':'uploaded'}
                    if world.move_after_upload:
                        world.tag_sha = 'f'*40
                    if world.timeout_once:
                        world.timeout_once = False
                        raise TimeoutError('response lost')
                elif host == 'api.github.com' and method == 'POST' and path == '/repos/Mostorm-Labs/axiom/releases':
                    if world.present:
                        self.status, self.payload = 422, {}
                    else:
                        world.present = True
                        self.status, self.payload = 201, json.loads(body) | {'id':10}
                elif host == 'api.github.com' and method == 'PATCH':
                    world.draft = False
                    self.status, self.payload = 200, {'id':10, 'draft':False}
                else:
                    raise AssertionError('unexpected request')
            def getresponse(self):
                parent = self
                class Response:
                    status = parent.status
                    def read(self, _):
                        return json.dumps(parent.payload).encode()
                return Response()
            def close(self):
                pass
        return Connection()

    def recover(self):
        transport = github_upload.GitHubUpload(10, 'synthetic-token', connection=self.connect)
        manifest_digest = hashlib.sha256(self.manifest).hexdigest()
        return upload_resume.execute(directory=self.root, identity=self.identity, facts=self.facts,
            digests=self.digests | {batch_manifest.NAME:manifest_digest},
            expected=set(self.digests) | {batch_manifest.NAME}, read_state=self.state,
            upload=transport.upload, publish=transport.publish)

    def start(self):
        transport = github_draft.GitHubDraft('synthetic-token', connection=self.connect)
        return draft_start.establish(identity=self.identity, facts=self.facts, digests=self.digests,
            expected=set(self.digests), api=self.api, artifact_bytes=lambda _:self.archive,
            asset_bytes=lambda _:self.manifest, create=transport.create)


class EndToEndRecovery(unittest.TestCase):
    def test_full_synthetic_create_upload_publish_and_idempotent_readback(self):
        with tempfile.TemporaryDirectory() as directory:
            github = InMemoryGitHub(Path(directory))
            github.present = False
            github.assets = []
            self.assertEqual(github.start()['release']['id'], 10)
            self.assertTrue(github.recover())
            self.assertFalse(github.draft)
            self.assertTrue(github.recover())
            self.assertEqual([method for _, method, _ in github.operations], ['POST','POST','POST','POST','PATCH'])
            self.assertTrue(github.operations[1][2].endswith('?name='+batch_manifest.NAME))

    def test_empty_draft_gets_immutable_batch_manifest_before_packages(self):
        with tempfile.TemporaryDirectory() as directory:
            github = InMemoryGitHub(Path(directory))
            github.assets = []
            self.assertTrue(github.recover())
            self.assertIn('?name='+batch_manifest.NAME, github.operations[0][2])
            self.assertFalse(github.draft)
            self.assertEqual(len(github.operations), 4)

    def test_idempotent_timeout_and_complete_readback(self):
        with tempfile.TemporaryDirectory() as directory:
            github = InMemoryGitHub(Path(directory))
            github.timeout_once = True
            self.assertTrue(github.recover())
            self.assertFalse(github.draft)
            self.assertEqual(len(github.operations), 3)
            self.assertTrue(github.recover())
            self.assertEqual(len(github.operations), 3)

    def test_cross_run_or_moved_tag_cannot_finalize(self):
        with tempfile.TemporaryDirectory() as directory:
            github = InMemoryGitHub(Path(directory))
            github.artifact['workflow_run']['id'] = 43
            with self.assertRaises(ValueError):
                github.recover()
            self.assertEqual(github.operations, [])
            github.artifact['workflow_run']['id'] = 42
            github.move_after_upload = True
            with self.assertRaises(ValueError):
                github.recover()
            self.assertTrue(github.draft)
            self.assertEqual([method for _,method,_ in github.operations], ['POST'])


if __name__ == '__main__':
    unittest.main()
