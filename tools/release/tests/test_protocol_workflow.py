"""Exercise the actual Actions job predicates without publishing anything."""
import json,re,subprocess,unittest
from pathlib import Path
WORKFLOW=Path(__file__).resolve().parents[3]/'.github/workflows/sdk-execute.yml'
def predicate(job,github,inputs,needs,variables=None):
 text=WORKFLOW.read_text();block=re.split(r'\n  (?=\S)',text.split('\n  '+job+':\n',1)[1],maxsplit=1)[0];condition=re.split(r'\n    [a-z-]+:',block.split('    if: >-\n',1)[1],maxsplit=1)[0]
 expression=' '.join(line.strip() for line in condition.splitlines())
 expression=re.sub(r'needs\.([\w-]+)',lambda m:'needs['+json.dumps(m[1])+']',expression)
 code='const [github,inputs,needs,vars]=JSON.parse(process.argv[1]); const cancelled=()=>false, startsWith=(a,b)=>a.startsWith(b); console.log(Boolean('+expression+'));'
 return subprocess.check_output(['node','-e',code,json.dumps([github,inputs,needs,variables or {}])],text=True).strip()=='true'
class WorkflowPublicationTests(unittest.TestCase):
 def setUp(self):
  self.github={'event_name':'workflow_dispatch','event':{'inputs':{}},'repository':'Mostorm-Labs/axiom','repository_id':'1306396623','ref':'refs/heads/main','ref_protected':True,'run_attempt':1,'actor':'luckievan','triggering_actor':'luckievan'};self.inputs={'protocol_publish':False,'protocol_validate':False,'web_preview':'off','publish_release':False,'browser_probe_only':False};self.needs={k:{'result':'skipped'} for k in ['identity','protocol-candidate','publish-web-preview','publish-npm']};self.needs['identity']['result']='success'
  for name in ('mac-owner','regression-proof'):self.needs[name]={'result':'success'}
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
  self.run_case(False,github={'event_name':'push','ref':'refs/tags/v2.3.0'},needs={'protocol-candidate':'success','publish-npm':'success'})
  statuses={**self.needs, 'protocol-candidate':{'result':'success'}, 'publish-npm':{'result':'success'}}
  self.assertFalse(predicate('publish-protocol', {**self.github,'event_name':'push','ref':'refs/tags/v2.3.0'},
                             self.inputs, statuses, {'AXIOM_RELEASE_SHADOW':'true'}))
 def test_candidate_only_for_required_routes(self):
  cases=[({'event_name':'pull_request'}, {}, False),
         ({}, {'protocol_validate':True}, True),
         ({}, {'web_preview':'validate'}, True),
         ({}, {'web_preview':'publish'}, True),
         ({'event_name':'push','ref':'refs/tags/v2.3.0'}, {}, True),
         ({}, {}, True),
         ({}, {'protocol_publish':True}, False),
         ({}, {'browser_probe_only':True}, False)]
  for gh,inputs,expected in cases:
   with self.subTest(gh=gh,inputs=inputs):
    args=({**self.github,**gh},{**self.inputs,**inputs},self.needs)
    retained=predicate('protocol-candidate',*args)
    disposable=predicate('protocol-check',*args)
    self.assertEqual(int(retained)+int(disposable),int(expected))
    self.assertEqual(disposable,not gh and inputs in ({},{'web_preview':'validate'}))
  # Unprotected main protocol_validate runs only credential-free protocol-validate-check, never protocol-candidate or mac-owner.
  unprot=({**self.github,'ref_protected':False},{**self.inputs,'protocol_validate':True},self.needs)
  self.assertFalse(predicate('protocol-candidate',*unprot))
  self.assertFalse(predicate('protocol-check',*unprot))
  self.assertFalse(predicate('mac-owner',*unprot))
  self.assertTrue(predicate('protocol-validate-check',*unprot))
  self.assertFalse(predicate('protocol-validate-check',self.github,{**self.inputs,'protocol_validate':True},self.needs))
  # PR 310 web_preview=single must never trigger protocol-candidate, protocol-validate-check, or publish-protocol.
  single=(self.github,{**self.inputs,'web_preview':'single'},self.needs)
  self.assertFalse(predicate('protocol-candidate',*single))
  self.assertFalse(predicate('protocol-validate-check',*single))
  self.assertFalse(predicate('publish-protocol',*single))
 def test_nonpublishing_and_failure_paths(self):
  self.run_case(False,github={'event_name':'pull_request'},needs={'protocol-candidate':'success','publish-web-preview':'success','publish-npm':'success'})
  self.run_case(False,inputs={'protocol_validate':True},needs={'protocol-candidate':'success'})
  self.run_case(False,inputs={'web_preview':'validate'},needs={'protocol-candidate':'success','publish-web-preview':'success'})
  self.run_case(False,inputs={'web_preview':'publish'},needs={'protocol-candidate':'failure','publish-web-preview':'success'})
  self.run_case(False,inputs={'web_preview':'publish'},needs={'protocol-candidate':'success','publish-web-preview':'failure'})
  self.run_case(False,inputs={'protocol_publish':True},github={'ref':'refs/heads/feature'})
  self.run_case(False,inputs={'protocol_publish':True},github={'repository':'other/repo'})
  for name in ('mac-owner','identity','regression-proof'):
   self.run_case(False,inputs={'protocol_publish':True},needs={name:'failure'})
  self.run_case(False,github={'event_name':'push','ref':'refs/tags/v2.3.0'},needs={'protocol-candidate':'success','publish-npm':'failure'})

 def test_local_release_is_not_a_public_pr_path(self):
  text = WORKFLOW.read_text()
  self.assertNotIn('mac-runner-probe:', text)
  self.assertIn("github.event.repository.private", text)
  self.assertIn("github.event_name == 'pull_request'", text)
  self.assertIn('needs: [mac-owner, identity, build, publish-web-first, verify-release, cleanup-delivery, regression-proof, release-conformance, release-semantic, protocol-candidate]', text)
