from importlib.util import module_from_spec, spec_from_file_location
import os
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
SHA = 'a' * 40


@patch.dict(os.environ, GITHUB_SHA=SHA, GITHUB_RUN_ID='1234', AXIOM_BUILD_NUMBER='150')
class TestRouting(TestCase):
    def test_manual_run_has_no_publication_or_hosted_selector(self):
        workflow = (ROOT/'.github/workflows/sdk-preview-release.yml').read_text()
        self.assertNotIn('actions: write', workflow)
        self.assertNotIn('actions/upload-artifact', workflow)
        self.assertNotIn('actions/download-artifact', workflow)
        for job in ['publish', 'publish-npm', 'publish-rn-npm']:
            condition = workflow.split('  '+job+':\n', 1)[1].split('    needs:', 1)[0]
            self.assertIn("startsWith(github.ref, 'refs/tags/v')", condition)
            self.assertIn("github.event_name == 'push' || inputs.publish_release", condition)
        rn = (ROOT/'.github/workflows/rn-sdk-release.yml').read_text()
        self.assertIn("github.event_name != 'pull_request'", rn)
        self.assertIn('github.triggering_actor == github.actor', rn)
        self.assertNotIn('secrets.', rn)
        self.assertNotIn('contents: write', rn)

    def test_direct_pr_policy_is_restricted_in_both_workflows(self):
        for name in ['ci-boundary-contract.yml', 'sdk-preview-release.yml']:
            text = (ROOT/'.github/workflows'/name).read_text()
            condition = text.split('runs-on: >-',1)[1].split('}}',1)[0]
            for term in ['github.event.repository.private', "github.base_ref == 'main'",
                         "github.event_name == 'pull_request'", "github.repository == 'Mostorm-Labs/axiom'",
                         'github.triggering_actor == github.actor', 'vars.AXIOM_LOCAL_ACTOR',
                         'github.event.pull_request.head.repo.full_name == github.repository',
                         'github.event.pull_request.user.login == github.actor', 'ubuntu-24.04']:
                self.assertIn(term,condition)
            self.assertNotIn('pull_request_target:',text)
            self.assertIn('persist-credentials: false',text)

    def test_emsdk_paths_on_both_pr_hosts(self):
        from tools.release.build_preview import emsdk_node
        root = Path('emsdk')
        for host, binary, npm in [('nt','node.exe','node_modules/npm/bin/npm-cli.js'),
                                  ('posix','bin/node','lib/node_modules/npm/bin/npm-cli.js')]:
            with patch.object(os, 'name', host):
                node, cli = emsdk_node(root)
            self.assertEqual(node,root/'node/24.19.0_64bit'/binary)
            self.assertEqual(cli,root/'node/24.19.0_64bit'/npm)

    def test_pr_packages_require_matching_merge_sha_and_build(self):
        import json
        import tempfile
        import zipfile
        module = spec_from_file_location('pr_summary', ROOT / '.github/routing/pr_summary.py')
        summary = module_from_spec(module)
        module.loader.exec_module(summary)
        version = json.loads((ROOT / 'sdk/version.json').read_text())['version']
        with tempfile.TemporaryDirectory() as temp, patch.dict(
                os.environ, ROOT=temp, AXIOM_BUILD_NUMBER='150', GITHUB_STEP_SUMMARY=temp+'/summary'):
            folder = Path(temp) / 'packet/packages'
            folder.mkdir(parents=True)
            for name in ['axiom-sdk-windows.zip', 'axiom-demo-windows.zip']:
                with zipfile.ZipFile(folder/name, 'w') as archive:
                    archive.writestr('manifest.json', json.dumps(dict(
                        source_revision=SHA, version=version, buildNumber=150)))
            summary.record('windows')
            self.assertEqual((Path(temp)/'summary').read_text().count('SHA256'), 2)
            for change in [dict(AXIOM_BUILD_NUMBER='151'), dict(GITHUB_SHA='b'*40)]:
                with patch.dict(os.environ, **change), self.assertRaises(ValueError):
                    summary.record('windows')

    def test_public_prs_never_select_persistent_workers(self):
        import subprocess
        code = """
const assert = require('node:assert/strict')
const expression = process.argv[1]
const run = new Function('github','vars','inputs','startsWith','return !!('+expression+')')
const base = {repository:'Mostorm-Labs/axiom',actor:'luckievan',triggering_actor:'luckievan',sha:'abc',
              event:{repository:{private:false},pull_request:{user:{login:'luckievan'},
                     head:{repo:{full_name:'Mostorm-Labs/axiom'}}}},base_ref:'main',
              ref:'refs/heads/ci/reviewed',event_name:'pull_request'}
function check(changes, inputs, expected) {
  assert.equal(run({...base,...changes},{},inputs,(s,p)=>s.startsWith(p)),expected)
}
if(process.argv[2]==='runner') {
  check({}, {}, false)
  check({actor:'external',triggering_actor:'external'}, {}, false)
  check({event:{...base.event,repository:{private:true}}}, {}, true)
} else {
  const manual={event_name:'workflow_dispatch',ref:'refs/heads/feature'}
  check(manual, {}, false)
  check(manual, {reviewed_sha:'abc'}, true)
  check(manual, {reviewed_sha:'def'}, false)
  check({...manual,triggering_actor:'external'}, {reviewed_sha:'abc'}, false)
  check({...manual,ref:'refs/heads/main'}, {}, true)
  check({...manual,ref:'refs/heads/main',actor:'external',triggering_actor:'external'}, {}, false)
  check({event_name:'push',ref:'refs/tags/v2.3.0'}, {}, true)
}
"""
        for workflow in ['ci-boundary-contract.yml', 'sdk-preview-release.yml']:
            text = (ROOT/'.github/workflows'/workflow).read_text()
            condition = text.split('runs-on: >-',1)[1].split('fromJSON(',1)[1].split("&&\n      '{",1)[0]
            subprocess.run(['node','-e',code,' '.join(condition.split()),'runner'],check=True)
        guard = text.split('  identity:',1)[1].split('    if: >-',1)[1].split('    runs-on:',1)[0]
        subprocess.run(['node','-e',code,' '.join(guard.split()),'event'],check=True)
