import sys,unittest
from unittest.mock import patch
from tools.release.protocol_run import verify
from tools.release import protocol_run
class ProvenanceTests(unittest.TestCase):
 def setUp(self):
  self.rev='a'*40;self.run={'id':12,'path':'.github/workflows/sdk-preview-release.yml','head_sha':self.rev,'status':'completed','run_attempt':1,'event':'workflow_dispatch','head_repository':{'full_name':'Mostorm-Labs/axiom'},'run_number':34};self.jobs=[{'name':'protocol-candidate','status':'completed','conclusion':'success'}]
 def test_accept_original_completed_candidate_even_when_other_jobs_failed(self):verify(self.run,self.jobs,'12',self.rev)
 def test_reusable_candidate_and_ambiguous_legacy_result(self):
  nested = [dict(self.jobs[0], name='sdk / protocol-candidate')]
  verify(self.run,nested,'12',self.rev)
  with self.assertRaises(ValueError): verify(self.run,nested+self.jobs,'12',self.rev)
 def test_retry_reads_original_attempt_not_latest(self):
  with patch.object(sys,'argv',['protocol_run.py','12',self.rev]),patch.object(protocol_run,'gh',side_effect=[self.run,{'jobs':self.jobs}]) as gh:
   protocol_run.main()
  self.assertTrue(gh.call_args_list[0].args[0].endswith('/12/attempts/1'))
  self.assertTrue(gh.call_args_list[1].args[0].endswith('/12/attempts/1/jobs?per_page=100'))
 def test_reject_untrusted_sources(self):
  for field,value in [('id',13),('path','.github/workflows/other.yml'),('head_sha','b'*40),('status','in_progress'),('run_attempt',2),('event','pull_request'),('head_repository',{'full_name':'attacker/axiom'})]:
   with self.subTest(field=field),self.assertRaises(ValueError):verify({**self.run,field:value},self.jobs,'12',self.rev)
 def test_reject_missing_or_failed_candidate(self):
  for jobs in ([],[{'name':'protocol-candidate','status':'completed','conclusion':'failure'}],self.jobs*2):
   with self.subTest(jobs=jobs),self.assertRaises(ValueError):verify(self.run,jobs,'12',self.rev)
 def test_reject_noncanonical_input(self):
  for run,rev in [('01',self.rev),('12','main'),('12','../x')]:
   with self.subTest(run=run,rev=rev),self.assertRaises(ValueError):verify(self.run,self.jobs,run,rev)
