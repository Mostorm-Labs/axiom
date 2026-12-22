"""Exercise the actual Actions job predicates without publishing anything."""
import json,re,subprocess,unittest
from pathlib import Path
WORKFLOW=Path(__file__).resolve().parents[3]/'.github/workflows/sdk-preview-release.yml'
def predicate(job,github,inputs,needs):
 text=WORKFLOW.read_text();block=re.split(r'\n  (?=\S)',text.split('\n  '+job+':\n',1)[1],maxsplit=1)[0];condition=block.split('    if: >-\n',1)[1].split('\n    needs:',1)[0]
 expression=' '.join(line.strip() for line in condition.splitlines())
 expression=re.sub(r'needs\.([\w-]+)',lambda m:'needs['+json.dumps(m[1])+']',expression)
 code='const [github,inputs,needs]=JSON.parse(process.argv[1]); const cancelled=()=>false, startsWith=(a,b)=>a.startsWith(b); console.log(Boolean('+expression+'));'
 return subprocess.check_output(['node','-e',code,json.dumps([github,inputs,needs])],text=True).strip()=='true'
class WorkflowPublicationTests(unittest.TestCase):
 def setUp(self):
  self.github={'event_name':'workflow_dispatch','repository':'Mostorm-Labs/axiom','ref':'refs/heads/main'};self.inputs={'protocol_publish':False,'protocol_validate':False,'web_preview':'off','publish_release':False,'browser_probe_only':False};self.needs={k:{'result':'skipped'} for k in ['identity','protocol-candidate','publish-web-preview','publish-npm']};self.needs['identity']['result']='success'
 def run_case(self,expected,*,github=None,inputs=None,needs=None):
  statuses={k:dict(v) for k,v in self.needs.items()};statuses.update({k:{'result':v} for k,v in (needs or {}).items()});self.assertEqual(predicate('publish-protocol',{**self.github,**(github or {})},{**self.inputs,**(inputs or {})},statuses),expected)
 def dispatch_guard(self,step,env):
  import os
  text=WORKFLOW.read_text().split('      - name: '+step+'\n',1)[1].split('\n      - name:',1)[0]
  shell=text.split('        run: |\n',1)[1]
  script='\n'.join(line[10:] for line in shell.splitlines() if line.startswith('          '))
  return subprocess.run(['bash','-c',script],env={**os.environ,**env},stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL).returncode==0
 def test_dispatch_guards_exclude_combined_modes(self):
  self.assertTrue(self.dispatch_guard('Validate protocol candidate dispatch',{'WEB_MODE':'off','OTHER_MODE':'false'}))
  self.assertFalse(self.dispatch_guard('Validate protocol candidate dispatch',{'WEB_MODE':'publish','OTHER_MODE':'false'}))
  self.assertFalse(self.dispatch_guard('Validate protocol candidate dispatch',{'WEB_MODE':'off','OTHER_MODE':'true'}))
  base={'GITHUB_REPOSITORY':'Mostorm-Labs/axiom','GITHUB_REF':'refs/heads/main','WEB_MODE':'off','OTHER_MODE':'false','SOURCE_RUN':'123','SOURCE_REVISION':'a'*40}
  self.assertTrue(self.dispatch_guard('Validate protocol-only publication dispatch',base))
  for override in ({'WEB_MODE':'publish'},{'OTHER_MODE':'true'},{'GITHUB_REF':'refs/heads/feature'},{'SOURCE_RUN':'0'},{'SOURCE_REVISION':'main'}):
   with self.subTest(override=override):self.assertFalse(self.dispatch_guard('Validate protocol-only publication dispatch',{**base,**override}))
 def test_actual_paths(self):
  self.run_case(True,inputs={'protocol_publish':True})
  self.run_case(True,inputs={'web_preview':'publish'},needs={'protocol-candidate':'success','publish-web-preview':'success'})
  self.run_case(True,github={'event_name':'push','ref':'refs/tags/v2.3.0'},needs={'protocol-candidate':'success','publish-npm':'success'})
 def test_candidate_only_for_required_routes(self):
  cases=[({'event_name':'pull_request'}, {}, True),
         ({}, {'protocol_validate':True}, True),
         ({}, {'web_preview':'validate'}, True),
         ({}, {'web_preview':'publish'}, True),
         ({'event_name':'push','ref':'refs/tags/v2.3.0'}, {}, True),
         ({}, {}, False),
         ({}, {'protocol_publish':True}, False),
         ({}, {'browser_probe_only':True}, False)]
  for gh,inputs,expected in cases:
   with self.subTest(gh=gh,inputs=inputs):self.assertEqual(predicate('protocol-candidate',{**self.github,**gh},{**self.inputs,**inputs},self.needs),expected)
 def test_nonpublishing_and_failure_paths(self):
  self.run_case(False,github={'event_name':'pull_request'},needs={'protocol-candidate':'success','publish-web-preview':'success','publish-npm':'success'})
  self.run_case(False,inputs={'protocol_validate':True},needs={'protocol-candidate':'success'})
  self.run_case(False,inputs={'web_preview':'validate'},needs={'protocol-candidate':'success','publish-web-preview':'success'})
  self.run_case(False,inputs={'web_preview':'publish'},needs={'protocol-candidate':'failure','publish-web-preview':'success'})
  self.run_case(False,inputs={'web_preview':'publish'},needs={'protocol-candidate':'success','publish-web-preview':'failure'})
  self.run_case(False,inputs={'protocol_publish':True},github={'ref':'refs/heads/feature'})
  self.run_case(False,inputs={'protocol_publish':True},github={'repository':'other/repo'})
  self.run_case(False,inputs={'protocol_publish':True},needs={'identity':'failure'})
  self.run_case(False,github={'event_name':'push','ref':'refs/tags/v2.3.0'},needs={'protocol-candidate':'success','publish-npm':'failure'})
  self.run_case(False,inputs={'mac_probe_only':True,'protocol_publish':True})
  self.run_case(False,inputs={'mac_probe_only':True,'web_preview':'publish'},needs={'protocol-candidate':'success','publish-web-preview':'success'})

 def test_mac_probe_is_manual_exact_reviewed_ref_without_credentials(self):
  text=WORKFLOW.read_text();block=text.split('  mac-runner-probe:\n',1)[1].split('  protocol-candidate:\n',1)[0]
  expression=' '.join(x.strip() for x in block.split('    if: >-\n',1)[1].split('    runs-on:',1)[0].splitlines())
  code='const [github,inputs,vars]=JSON.parse(process.argv[1]);console.log(Boolean('+expression+'));'
  github={'event_name':'workflow_dispatch','repository':'Mostorm-Labs/axiom','ref':'refs/heads/operation-parsing','actor':'luckievan','triggering_actor':'luckievan','sha':'abc'}
  inputs={'mac_probe_only':True,'mac_probe_revision':'abc','publish_release':False,'protocol_validate':False,'protocol_publish':False,'browser_probe_only':False,'web_preview':'off'}
  def check(g,i):return subprocess.check_output(['node','-e',code,json.dumps([g,i,{}])],text=True).strip()=='true'
  self.assertTrue(check(github,inputs))
  for g in ({**github,'event_name':'pull_request'},{**github,'actor':'attacker'},{**github,'triggering_actor':'attacker'},{**github,'sha':'other'},{**github,'ref':'refs/heads/main'}):self.assertFalse(check(g,inputs))
  for change in ({'mac_probe_only':False},{'protocol_publish':True},{'publish_release':True},{'browser_probe_only':True},{'protocol_validate':True},{'web_preview':'publish'}):self.assertFalse(check(github,{**inputs,**change}))
  self.assertIn('permissions: {}',block)
  self.assertNotIn('uses:',block)
  self.assertNotIn('secrets.',block)
  self.assertNotIn('github.token',block)
