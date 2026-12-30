import sys,unittest
from unittest.mock import patch
from tools.release.protocol_run import verify
from tools.release import protocol_run
class ProvenanceTests(unittest.TestCase):
 def setUp(self):
  self.rev='a'*40;self.run={'id':12,'path':'.github/workflows/sdk-preview-release.yml','head_sha':self.rev,'status':'completed','run_attempt':1,'event':'workflow_dispatch','head_repository':{'full_name':'Mostorm-Labs/axiom'},'run_number':34};self.jobs=[{'id':101,'run_id':12,'runner_id':490,'head_sha':self.rev,'run_attempt':1,'name':'protocol-candidate','status':'completed','conclusion':'success'}]
 def test_accept_original_completed_candidate_even_when_other_jobs_failed(self):verify(self.run,self.jobs,'12',self.rev)
 def test_reusable_candidate_and_ambiguous_legacy_result(self):
  nested = [dict(self.jobs[0], name='sdk / protocol-candidate')]
  verify(self.run,nested,'12',self.rev)
  with self.assertRaises(ValueError): verify(self.run,nested+self.jobs,'12',self.rev)
 def test_retry_reads_original_attempt_not_latest(self):
  with patch.object(sys,'argv',['protocol_run.py','12',self.rev]),patch.object(protocol_run,'gh',side_effect=[self.run,{'jobs':self.jobs,'total_count':1}]) as gh:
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

 def test_current_job_lookup_checks_both_names_before_accepting_any(self):
  nested = dict(self.jobs[0], name='sdk / protocol-candidate')
  self.assertEqual(protocol_run.candidate([nested], '12', self.rev), 101)
  for change in [dict(run_id=13),dict(head_sha='b'*40),dict(run_attempt=2),dict(runner_id=0),
                dict(id=None),dict(name='other / protocol-candidate'),dict(name='sdk / protocol-candidate '),
                dict(status='queued'),dict(conclusion='skipped')]:
   bad = dict(nested, **change)
   with self.subTest(patch=change),self.assertRaises(ValueError):
    protocol_run.candidate([bad], '12', self.rev)
  with self.assertRaises(ValueError):
   protocol_run.candidate(self.jobs+[dict(nested,conclusion='failure')], '12', self.rev)
  with patch.object(sys,'argv',['protocol_run.py','--job','12',self.rev]),patch.object(
          protocol_run,'gh',return_value={'jobs':[nested],'total_count':2}),self.assertRaises(ValueError):
   protocol_run.main()

 def test_only_incomplete_live_attempt_can_wait_for_protocol_visibility(self):
  live = dict(self.run,status='in_progress')
  partial = dict(jobs=self.jobs,total_count=2)
  ready = dict(jobs=self.jobs,total_count=1)
  def replay(*responses):
   with patch.object(protocol_run,'gh',side_effect=responses),patch.object(protocol_run.time,'sleep'):
    return protocol_run.retained_jobs('attempt','12',self.rev,True)
  self.assertEqual(replay(dict(jobs=[],total_count=0),live,partial,live,ready),self.jobs)
  for steps in [(partial,self.run),(partial,dict(live,run_attempt=2)),(partial,dict(live,head_sha='bad')),
                (partial,live,dict(jobs=[dict(self.jobs[0],id=111)],total_count=1)),
                (dict(jobs=self.jobs*2,total_count=3),),(partial,live)*5+(partial,)]:
   with self.assertRaises(ValueError): replay(*steps)

 def test_current_later_attempt_requires_complete_paged_jobs(self):
  prefix=[{'id':i,'name':'other'} for i in range(1,101)]
  candidate=dict(self.jobs[0],id=501,run_attempt=2)
  pages=[dict(jobs=prefix,total_count=101),dict(jobs=[candidate],total_count=101)]
  with patch.object(protocol_run,'gh',side_effect=pages) as gh:
   self.assertEqual(protocol_run.retained_jobs('attempt','12',self.rev,True,2),prefix+[candidate])
  self.assertTrue(gh.call_args_list[1].args[0].endswith('&page=2'))
  with self.assertRaises(ValueError):
   protocol_run.candidate([candidate], '12', self.rev, 1)
