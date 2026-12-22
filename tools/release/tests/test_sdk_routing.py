from importlib.util import module_from_spec, spec_from_file_location
import os
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
spec = spec_from_file_location('route', ROOT / '.github/routing/route.py')
route = module_from_spec(spec)
spec.loader.exec_module(route)
SHA = 'a' * 40


def job(target='windows', **overrides):
    number, name, group = route.TARGETS[target]
    return dict(dict(name='Local '+target, head_sha=SHA, run_attempt=1, runner_id=number,
                     runner_name=name, runner_group_name=group, status='in_progress',
                     steps=[{'name':'Wait for grant','status':'in_progress'}], html_url='run'),**overrides)


@patch.dict(os.environ, GITHUB_SHA=SHA, GITHUB_RUN_ID='1234', AXIOM_BUILD_NUMBER='150')
class TestRouting(TestCase):
    def test_only_positively_identified_preflight_can_claim(self):
        for target in route.TARGETS:
            self.assertTrue(route.ready(job(target), target, SHA))
        for change in (dict(head_sha='b'*40), dict(run_attempt=2), dict(runner_id=464),
                       dict(runner_group_name='Default'), dict(runner_name='other'),
                       dict(steps=[]), dict(status='queued'), dict(status='completed')):
            self.assertFalse(route.ready(job(**change), 'windows', SHA))

    def test_fresh_child_receives_parent_build_and_sha(self):
        with patch.object(route,'api', side_effect=[{'workflow_run_id':88},{'jobs':[job()]}]) as api:
            self.assertEqual(route.route('windows'),'88')
            self.assertEqual(api.call_args_list[0].args[1],dict(ref='main', inputs=dict(
                revision=SHA, build='150', parent='1234', target='windows')))
            self.assertEqual(api.call_count,2)

    def test_offline_busy_timeout_or_missing_desktop_is_not_granted(self):
        for candidate in ([],[job(status='queued')],[job(status='completed')],[job(steps=[])]):
            with patch.object(route,'api',side_effect=[{'workflow_run_id':77},{'jobs':candidate},{}]) as api, \
                    patch.object(route.time,'monotonic',side_effect=[0,2,121]), patch.object(route.time,'sleep'):
                self.assertEqual(route.route('windows'),'')
                api.assert_called_with('runs/77/cancel',{})

    def test_no_grant_on_dispatch_query_or_cancellation_error(self):
        for replies in ([OSError()], [{}], [{'workflow_run_id':22},OSError(),OSError()]):
            with patch.object(route,'api',side_effect=replies):
                self.assertEqual(route.route('windows'),'')

    def test_late_claim_is_rejected(self):
        with patch.object(route,'api',side_effect=[{'workflow_run_id':11},{'jobs':[job()]},{}]) as api, \
                patch.object(route.time,'monotonic',side_effect=[0,119,121,126]), patch.object(route.time,'sleep'):
            self.assertEqual(route.route('windows'),'')
            api.assert_called_with('runs/11/cancel',{})

    def test_never_fallback_after_grant(self):
        for state in ['failure','cancelled','skipped','timed_out','success']:
            with patch.object(route,'jobs',return_value=[job(status='completed',conclusion=state, steps=[])]):
                with self.assertRaises(RuntimeError):
                    route.wait('11','windows')
        uploaded = [dict(name='Upload verified payload',conclusion='success')]
        with patch.object(route,'jobs',return_value=[job(status='completed',conclusion='success',steps=uploaded)]):
            route.wait('11','windows')

    def test_local_job_has_no_release_authority(self):
        local = (ROOT/'.github/workflows/sdk-local.yml').read_text()
        for forbidden in ['secrets.', 'actions: write', 'contents: write','npm publish','gh release','pull_request:']:
            self.assertNotIn(forbidden,local)
        self.assertLess(local.index('Wait for grant'),local.index('actions/checkout@'))
        self.assertIn('github.sha == inputs.revision',local)
        self.assertIn('persist-credentials: false',local)
        self.assertIn('always() && runner.name',local)

    def test_default_group_matches_actual_jobs_api(self):
        # 157398198397 used group Default in runs-on, reported lowercase by the API.
        self.assertTrue(route.ready(job('macos-arm64', runner_id=490, runner_name='mac-ci-arm64-02',
                                        runner_group_name='default'), 'macos-arm64', SHA))
        self.assertFalse(route.ready(job('macos-arm64', runner_group_name='mac-ci-group'),'macos-arm64',SHA))

    def test_checked_in_child_requires_exact_active_parent_and_grant(self):
        import subprocess
        import textwrap
        source = (ROOT/'.github/workflows/sdk-local.yml').read_text()
        script = textwrap.dedent(source.split('          script: |\n',1)[1].split('\n      - uses:',1)[0])
        harness = """
        const assert = require('node:assert/strict')
        const execute = new (async () => {}).constructor('github','context',process.argv[1])
        const context = {repo:{owner:'Mostorm-Labs',repo:'axiom'}, runId:44, sha:'a'.repeat(40)}
        const base = {path:'.github/workflows/sdk-preview-release.yml',event:'workflow_dispatch',
                      head_sha:context.sha, run_attempt:1,status:'in_progress',run_number:150}
        const originalNow = Date.now
        async function check(change,expected=true,artifact='grant-windows-44-150') {
          let time = 0
          Date.now = () => (time += 100000)
          global.setTimeout = f => f()
          const github = {rest:{actions:{
            async getWorkflowRun({run_id}) {
              assert.equal(run_id,1234)
              return {data:{...base,...change}}
            },
            async listWorkflowRunArtifacts({name}) {
              return {data:{artifacts:[{name:artifact,expired:false}]}}
            }
          }}}
          if (expected) await execute(github,context)
          else await assert.rejects(execute(github,context),/Parent mismatch|No permission/)
          Date.now = originalNow
        }
        ;(async () => {
          await check({})
          for (const state of [{status:'completed'},{event:'pull_request'},{head_sha:'b'.repeat(40)},
                               {run_attempt:2},{run_number:149},{path:'.github/workflows/other.yml'}])
            await check(state,false)
          await check({},false,'grant-windows-45-150')
          process.env.TARGET='macos-arm64'
          process.env.AXIOM_BUILD_NUMBER='0'
          await check({path:'.github/workflows/rn-sdk-release.yml'},true,'grant-macos-arm64-44-0')
        })().catch(e=>{ console.error(e); process.exit(1) })
        """
        subprocess.run(['node','-e',harness,script],check=True,timeout=10,
                       env=dict(os.environ,TARGET='windows',PARENT_RUN='1234'))

    def test_direct_pr_policy_is_restricted_in_both_workflows(self):
        for name in ['ci-boundary-contract.yml', 'sdk-preview-release.yml']:
            text = (ROOT/'.github/workflows'/name).read_text()
            if name == 'sdk-preview-release.yml':
                condition = text.split('Select trusted private PR desktop workers', 1)[1].split('        id: direct', 1)[0]
                self.assertIn('runs-on: ubuntu-24.04', text.split('  identity:\n', 1)[1].split('  browser-probe:\n', 1)[0])
            else:
                condition = text.split('runs-on: >-',1)[1].split('}}',1)[0]
            for term in ['github.event.repository.private', "github.base_ref == 'main'",
                         "github.event_name == 'pull_request'", "github.repository == 'Mostorm-Labs/axiom'",
                         'github.triggering_actor == github.actor', 'vars.AXIOM_LOCAL_ACTOR',
                         'github.event.pull_request.head.repo.full_name == github.repository',
                         'github.event.pull_request.user.login == github.actor']:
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
