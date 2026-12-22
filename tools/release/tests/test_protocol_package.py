import json,os,sys,tempfile,unittest
from pathlib import Path
from unittest.mock import patch
from tools.release import protocol_package as p
BASE=json.loads((p.ROOT/"sdk/version.json").read_text())["version"]
class PackageTests(unittest.TestCase):
 def git(self,*args,**kwargs):return '' if args[0][:2]==['git','status'] else 'a'*40+'\n'
 def candidate(self,folder,version=None,tag='latest'):
  with patch.object(p,'check'),patch.object(p.subprocess,'check_output',side_effect=self.git):return p.pack(Path(folder),23,version,tag)
 def invoke(self,path,run='123',build='23',extra=()):
  args=['protocol_package.py','publish','--tarball',str(path),'--confirm-package','@mostorm/axiom-protocol','--expected-run',run,'--expected-build',build,*extra]
  with patch.object(p,'check'),patch.object(p.subprocess,'check_output',side_effect=self.git),patch.object(sys,'argv',args),patch.dict(os.environ,{'AXIOM_PROTOCOL_PUBLISH':'1'}),patch.object(p,'publish_exact',return_value='verified') as publish:
   p.main();return publish.call_args
 def test_official_and_preview_publication_use_exact_verified_artifact(self):
  for version,tag in [(None,'latest'),(BASE+'-web.123.1','web-preview')]:
   with self.subTest(tag=tag),tempfile.TemporaryDirectory() as d:
    path=self.candidate(d,version,tag);call=self.invoke(path);self.assertEqual(call.args[0],path.resolve());self.assertEqual(call.args[1],version or BASE);self.assertEqual(call.args[2],tag)
 def test_rejects_foreign_run_build_and_version_without_publishing(self):
  with tempfile.TemporaryDirectory() as d:
   path=self.candidate(d,BASE+'-web.123.1','web-preview')
   for kwargs in [{'run':'124'},{'build':'24'},{'extra':('--expected-version',BASE+'-web.999.1')}]:
    with self.subTest(kwargs=kwargs),self.assertRaises(SystemExit):self.invoke(path,**kwargs)
 def test_rejects_invalid_version_and_tag_pair(self):
  for version,tag in [(BASE+'-web.12.2','web-preview'),(BASE,'web-preview'),(BASE+'-web.12.1','latest')]:
   with self.subTest(version=version,tag=tag),tempfile.TemporaryDirectory() as d,self.assertRaises(ValueError):self.candidate(d,version,tag)
