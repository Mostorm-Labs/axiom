import hashlib
import json
import unittest
from unittest.mock import patch
from tools.release import candidate_binding as cb, candidate_evidence as ce


class CandidateEvidence(unittest.TestCase):
    def setUp(self):
        self.record = dict(repository_id=1306396623, run=12345, attempt=2, sha='a'*40,
                           ref='refs/tags/v2.12.7-rc.4', build=258, digests={'axiom.zip':'c'*64})
        self.raw = (json.dumps(self.record, sort_keys=True, separators=(',', ':'))+'\n').encode()
        self.binding = cb.Binding('v2.12.7-rc.4','2.12.7','a'*40,12345,2,258,hashlib.sha256(self.raw).hexdigest())

    def test_manifest_preserves_candidate_build_and_ref(self):
        self.assertEqual(ce.verify_manifest(self.binding,self.raw,{'axiom.zip'}), {'axiom.zip':'c'*64})
        self.assertNotEqual(self.record['build'], 4)  # rc ordinal is not Build
        self.assertNotEqual(self.record['build'], 998)  # later promotion run number
        self.assertNotEqual(self.record['build'], 999)  # later recovery run number

    def test_manifest_rejects_byte_changes_cross_run_and_wrong_scope(self):
        for changed in (self.raw+b' ', self.raw.replace(b'rc.4',b'rc.3'), self.raw.replace(b'12345',b'12346')):
            with self.subTest(changed=changed), self.assertRaises(ValueError):
                ce.verify_manifest(self.binding,changed,{'axiom.zip'})
        with self.assertRaises(ValueError): ce.verify_manifest(self.binding,self.raw,{'other.zip'})

    def test_job_validator_requires_every_exact_successful_step(self):
        jobnames = list(ce.round_evidence.EXTRA)
        jobs=[]
        for i,name in enumerate(jobnames):
            jobs.append(dict(name=name,run_id=12345,run_attempt=2,head_sha='a'*40,status='completed',
                             conclusion='success',runner_id=i+1,
                             steps=[dict(name=s,status='completed',conclusion='success',number=j+1)
                                    for j,s in enumerate(ce.round_evidence.EXTRA[name])]))
        run=dict(id=12345,run_attempt=2,run_number=258,head_sha='a'*40,head_branch='v2.12.7-rc.4',
                 event='push',path='.github/workflows/sdk-preview-release.yml',status='completed',conclusion='success',
                 repository={'id':1306396623},head_repository={'id':1306396623})
        with patch.object(ce.producer_evidence,'validate',return_value=True):
            self.assertTrue(ce.verify_jobs(self.binding,run,jobs,len(jobs)))
            jobs[0]['steps'][0]['conclusion']='skipped'
            with self.assertRaises(ValueError): ce.verify_jobs(self.binding,run,jobs,len(jobs))
            with self.assertRaises(ValueError): ce.verify_jobs(self.binding,run | {'run_number':999},jobs,len(jobs))


if __name__ == '__main__': unittest.main()
