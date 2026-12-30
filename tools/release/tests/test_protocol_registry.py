import json,os,tempfile,unittest
from pathlib import Path
from unittest.mock import patch
from types import SimpleNamespace
from tools.release import protocol_registry as r
class RegistryTests(unittest.TestCase):
 def setUp(self):
  self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup);self.p=Path(self.tmp.name)/'a.tgz';self.p.write_bytes(b'candidate');self.value={'name':r.NAME,'version':'2.3.0','dist.integrity':r.integrity(self.p)}
 def result(self,body=None,code=0):return SimpleNamespace(returncode=code,stdout=json.dumps(body),stderr='')
 def test_registry_reads_do_not_reuse_npm_cache(self):
  with patch.object(r.subprocess,'run',return_value=self.result({})) as invoke:
   r.npm('view','name');r.npm('view','name')
  first,second=[call.args[0] for call in invoke.call_args_list]
  caches=[[a for a in args if a.startswith('--cache=')][0] for args in (first,second)]
  self.assertNotEqual(caches[0],caches[1]);self.assertIn('--fetch-retries=0',first)
 @patch.dict(os.environ,{},clear=True)
 def test_missing_credentials_never_contacts_registry(self):
  with patch.object(r,'npm') as npm,self.assertRaises(RuntimeError):r.publish_exact(self.p,'2.3.0','latest')
  npm.assert_not_called()
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_absent_publish_and_verify(self):
  responses=iter([self.result('user'),self.result({'error':{'code':'E404'}},1),self.result({'name':r.NAME,'versions':['2.2.0'],'dist-tags':{'latest':'2.2.0'}}),self.result({}),self.result(self.value),self.result({'latest':'2.3.0'})])
  with patch.object(r,'npm',side_effect=lambda *args:next(responses)) as calls:self.assertEqual(r.publish_exact(self.p,'2.3.0','latest'),'published-and-verified');self.assertEqual(calls.call_count,6)
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_empty_initialized_namespace_publishes_first_candidate_only_when_authorized(self):
  missing=self.result({'error':{'code':'E404'}},1)
  parent=self.result({'name':r.NAME,'versions':[],'dist-tags':{}})
  with patch.object(r,'npm',side_effect=[self.result('user'),missing,parent]) as calls,self.assertRaises(RuntimeError):
   r.publish_exact(self.p,'2.3.0','latest',allow_first=False)
  self.assertEqual(calls.call_count,3)
  responses=[self.result('user'),missing,parent,self.result({}),self.result(self.value),self.result({'latest':'2.3.0'})]
  with patch.object(r,'npm',side_effect=responses) as calls:
   self.assertEqual(r.publish_exact(self.p,'2.3.0','latest',allow_first=False,allow_empty=True,allow_newer_latest=True),'published-and-verified')
   self.assertIn('--tag=latest',calls.call_args_list[3].args)
  forbidden=self.result({'error':{'code':'E403'}},1)
  with patch.object(r,'npm',side_effect=[self.result('user'),missing,parent,forbidden,missing]) as calls,self.assertRaises(RuntimeError):
   r.publish_exact(self.p,'2.3.0','latest',allow_first=False,allow_empty=True)
  self.assertEqual(calls.call_count,5)
  hidden=self.result({'error':{'code':'E404'}},1)
  with patch.object(r,'npm',side_effect=[self.result('user'),missing,hidden]) as calls,self.assertRaises(RuntimeError):
   r.publish_exact(self.p,'2.3.0','latest',allow_first=False,allow_empty=True)
  self.assertEqual(calls.call_count,3)
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_identical_never_republishes(self):
  responses=iter([self.result('user'),self.result(self.value),self.result({'latest':'2.3.0'})])
  with patch.object(r,'npm',side_effect=lambda *args:next(responses)) as calls:self.assertEqual(r.publish_exact(self.p,'2.3.0','latest'),'already-published-identical');self.assertEqual(calls.call_count,3)
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_mismatch_and_tag_fail_closed(self):
  for value,tags in [({**self.value,'dist.integrity':'bad'},None),(self.value,{'latest':'9.0.0'})]:
   with self.subTest(value=value,tags=tags):
    responses=iter([self.result('user'),self.result(value),self.result(tags)])
    with patch.object(r,'npm',side_effect=lambda *args:next(responses)),self.assertRaises(RuntimeError):r.publish_exact(self.p,'2.3.0','latest')
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_network_failure_is_not_absence(self):
  with patch.object(r,'npm',side_effect=[self.result('user'),self.result({'error':{'code':'E503'}},1)]),self.assertRaises(RuntimeError):r.publish_exact(self.p,'2.3.0','latest')
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_publish_race_verifies_exact_content(self):
  responses=iter([self.result('user'),self.result({'error':{'code':'E404'}},1),self.result({'name':r.NAME,'versions':['2.2.0'],'dist-tags':{'latest':'2.2.0'}}),self.result({'error':{'code':'E409'}},1),self.result(self.value),self.result({'latest':'2.3.0'})])
  with patch.object(r,'npm',side_effect=lambda *args:next(responses)):self.assertEqual(r.publish_exact(self.p,'2.3.0','latest'),'already-published-identical-after-race')
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_null_is_not_absence(self):
  with patch.object(r,'npm',side_effect=[self.result('user'),self.result(None)]) as calls,self.assertRaises(RuntimeError):
   r.publish_exact(self.p,'2.3.0','latest')
  self.assertEqual(calls.call_count,2)
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy','FIRST_PUBLISH':''})
 def test_hidden_or_inconsistent_parent_never_authorizes_publish(self):
  missing=self.result({'error':{'code':'E404'}},1)
  for parent in [missing,self.result(None),self.result({'name':r.NAME,'versions':['2.3.0'],'dist-tags':{}})]:
   with patch.object(r,'npm',side_effect=[self.result('user'),missing,parent]) as calls,self.assertRaises(RuntimeError):
    r.publish_exact(self.p,'2.3.0','latest')
   self.assertEqual(calls.call_count,3)
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy','FIRST_PUBLISH':'@mostorm/axiom-protocol@2.3.0'})
 def test_automatic_mode_rejects_unconfirmed_first_creation_even_with_legacy_override(self):
  missing=self.result({'error':{'code':'E404'}},1)
  with patch.object(r,'npm',side_effect=[self.result('user'),missing,missing]) as calls,self.assertRaises(RuntimeError):
   r.publish_exact(self.p,'2.3.0','latest',allow_first=False)
  self.assertEqual(calls.call_count,3)
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_identical_older_version_does_not_move_latest(self):
  responses=iter([self.result('user'),self.result(self.value),self.result({'latest':'3.2.0'})])
  with patch.object(r,'npm',side_effect=lambda *args:next(responses)) as calls:
   self.assertEqual(r.publish_exact(self.p,'2.3.0','latest',allow_newer_latest=True),'already-published-identical')
   self.assertEqual(calls.call_count,3)
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_missing_older_version_uses_unique_recovery_tag_without_moving_latest(self):
  missing=self.result({'error':{'code':'E404'}},1)
  parent=self.result({'name':r.NAME,'versions':['2.2.0','3.2.0'],'dist-tags':{'latest':'3.2.0'}})
  responses=iter([self.result('user'),missing,parent,self.result({}),self.result(self.value),
                  self.result({'latest':'3.2.0','axiom-recovery-42-1':'2.3.0'})])
  with patch.object(r,'npm',side_effect=lambda *args:next(responses)) as calls:
   self.assertEqual(r.publish_exact(self.p,'2.3.0','latest',allow_first=False,
       recovery_tag='axiom-recovery-42-1',allow_newer_latest=True),'published-and-verified')
  publish=calls.call_args_list[3].args
  self.assertIn('--tag=axiom-recovery-42-1',publish)
  self.assertNotIn('--tag=latest',publish)
 @patch.dict(os.environ,{'NODE_AUTH_TOKEN':'dummy'})
 def test_older_recovery_rejects_occupied_auxiliary_tag(self):
  missing=self.result({'error':{'code':'E404'}},1)
  parent=self.result({'name':r.NAME,'versions':['3.2.0'],'dist-tags':{'latest':'3.2.0','axiom-recovery-42-1':'1.0.0'}})
  with patch.object(r,'npm',side_effect=[self.result('user'),missing,parent]) as calls,self.assertRaises(RuntimeError):
   r.publish_exact(self.p,'2.3.0','latest',allow_first=False,recovery_tag='axiom-recovery-42-1',allow_newer_latest=True)
  self.assertEqual(calls.call_count,3)
