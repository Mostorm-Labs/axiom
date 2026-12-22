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
