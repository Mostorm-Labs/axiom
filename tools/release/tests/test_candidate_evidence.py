import hashlib
import io
import zipfile
import json
import unittest
from tools.release import candidate_binding as cb, candidate_evidence as ce


class CandidateEvidence(unittest.TestCase):
    def setUp(self):
        self.record = dict(repository_id=1306396623, run=12345, attempt=2, sha='a'*40,
                           ref='refs/tags/v2.12.7-rc.4', build=258, digests={name:'c'*64 for name in ce.package_inventory.EXPECTED | {'SHA256SUMS','release.json'}})
        self.raw = (json.dumps(self.record, sort_keys=True, separators=(',', ':'))+'\n').encode()
        self.binding = cb.Binding('v2.12.7-rc.4','full','2.12.7','a'*40,12345,2,258,hashlib.sha256(self.raw).hexdigest())

    def test_manifest_preserves_candidate_build_and_ref(self):
        self.assertEqual(ce.verify_manifest(self.binding,self.raw,set(self.record['digests'])), self.record['digests'])
        self.assertNotEqual(self.record['build'], 4)  # rc ordinal is not Build
        self.assertNotEqual(self.record['build'], 998)  # later promotion run number
        self.assertNotEqual(self.record['build'], 999)  # later recovery run number

    def test_manifest_rejects_byte_changes_cross_run_and_wrong_scope(self):
        for changed in (self.raw+b' ', self.raw.replace(b'rc.4',b'rc.3'), self.raw.replace(b'12345',b'12346')):
            with self.subTest(changed=changed), self.assertRaises(ValueError):
                ce.verify_manifest(self.binding,changed,set(self.record['digests']))
        with self.assertRaises(ValueError): ce.verify_manifest(self.binding,self.raw,{'other.zip'})

    def test_web_inventory_contains_only_original_web_package(self):
        web = cb.Binding('web-v2.12.7-rc.4','web','2.12.7','a'*40,12345,2,258,'b'*64)
        self.assertEqual(ce.expected_assets(web), {'mostorm-axiom-2.12.7.tgz'})
        with self.assertRaises(ValueError): ce.expected_assets(web,include_mcp=True)
        self.assertNotIn('mostorm-axiom-2.12.7.tgz', ce.expected_assets(self.binding))

    def test_authenticated_manifest_artifact_binds_source_and_attempt(self):
        archive = io.BytesIO()
        with zipfile.ZipFile(archive,'w') as z:
            z.writestr('axiom-release-batch.json',self.raw)
        data = archive.getvalue()
        artifact = dict(id=77,name='axiom-release-batch-2.json',expired=False,
                        digest='sha256:'+hashlib.sha256(data).hexdigest(),
                        workflow_run=dict(id=12345,head_sha='a'*40,repository_id=1306396623,head_repository_id=1306396623))
        job = dict(name='sdk / verify-release',run_id=12345,run_attempt=2,head_sha='a'*40,
                   status='completed',conclusion='success',steps=[
                       dict(name='Record verified batch manifest',status='completed',conclusion='success'),
                       dict(name='Retain immutable verified batch manifest',status='completed',conclusion='success')])
        self.assertEqual(ce.verify_manifest_artifact(self.binding,job=job,artifact=artifact,
                         download=lambda _:data,expected=set(self.record['digests'])),self.record['digests'])
        with self.assertRaises(ValueError):
            ce.verify_manifest_artifact(self.binding,job=job | {'run_attempt':1},artifact=artifact,
                                        download=lambda _:data,expected=set(self.record['digests']))
        with self.assertRaises(ValueError):
            ce.verify_manifest_artifact(self.binding,job=job,artifact=artifact,
                                        download=lambda _:data+b'x',expected=set(self.record['digests']))

    def test_job_validator_requires_every_exact_successful_step(self):
        names = list(ce.producer_evidence.ORDER) + list(ce.round_evidence.EXTRA)
        jobs=[]
        for i,name in enumerate(names):
            steps = ce.producer_evidence.ORDER.get(name) or ce.round_evidence.EXTRA[name]
            runner = {'sdk / Build and verify windows':464, 'sdk / native-sdk / native (apple)':666}.get(name,101)
            jobs.append(dict(id=i+1,name=name,run_id=12345,run_attempt=2,head_sha='a'*40,status='completed',
                             conclusion='success',runner_id=runner,
                             runner_name={464:'windows-ci-01',666:'mac-ci-arm64-03-Gin'}.get(runner,'hosted'),
                             runner_group_name={464:'windows-build-signing',666:'Default'}.get(runner,'hosted'),
                             runner_group_id=1,labels=['self-hosted','macOS','ARM64','mac-ci-arm64-03'],
                             steps=[dict(name=s,status='completed',conclusion='success',number=j+1)
                                    for j,s in enumerate(steps)]))
        run=dict(id=12345,run_attempt=2,run_number=258,head_sha='a'*40,head_branch='v2.12.7-rc.4',
                 event='push',path='.github/workflows/sdk-preview-release.yml',status='completed',conclusion='success',
                 repository={'id':1306396623},head_repository={'id':1306396623})
        self.assertTrue(ce.verify_jobs(self.binding,run,jobs,len(jobs)))
        jobs[0]['steps'][0]['conclusion']='skipped'
        with self.assertRaises(ValueError): ce.verify_jobs(self.binding,run,jobs,len(jobs))
        jobs[0]['steps'][0]['conclusion']='success'
        jobs[1]['runner_id']=465
        with self.assertRaises(ValueError): ce.verify_jobs(self.binding,run,jobs,len(jobs))
        jobs[1]['runner_id']=464
        with self.assertRaises(ValueError): ce.verify_jobs(self.binding,run | {'run_number':999},jobs,len(jobs))
        with self.assertRaises(ValueError): ce.verify_jobs(self.binding,run,jobs,len(jobs)-1)



if __name__ == '__main__': unittest.main()
