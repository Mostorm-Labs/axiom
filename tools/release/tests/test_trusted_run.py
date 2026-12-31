import copy
import unittest
from unittest.mock import patch

from tools.release import github_read, trusted_run


class TrustedRun(unittest.TestCase):
    def setUp(self):
        self.sha, self.tag_id = 'a'*40, 'b'*40
        self.actor = {'id': 55, 'login': 'alice', 'type': 'User'}
        self.event = dict(repository='Mostorm-Labs/axiom', repository_id=1306396623, event='push',
                          deleted=False, forced=False, sha=self.sha, ref='refs/tags/v3.1.0',
                          workflow_sha=self.sha, workflow_ref='Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@refs/tags/v3.1.0',
                          control_sha=self.sha, control_ref='Mostorm-Labs/axiom/.github/workflows/sdk-execute.yml@refs/heads/main',
                          actor='alice', triggering_actor='alice', actor_id=55, run_id=42, attempt=1, build=17,
                          runner_name='windows-ci-01', runner_environment='self-hosted', runner_os='Windows', runner_arch='X64')
        run = dict(id=42, run_attempt=1, run_number=17, head_sha=self.sha, head_branch='v3.1.0', event='push',
                   path='.github/workflows/sdk-preview-release.yml', status='in_progress',
                   repository={'id': 1306396623}, head_repository={'id': 1306396623},
                   actor=self.actor, triggering_actor=self.actor)
        proof = dict(id=5, name='shadow-admission / admission', status='completed', conclusion='success',
                     run_id=42, run_attempt=1, head_sha=self.sha,
                     steps=[dict(name='Verify read-only tag admission', status='completed', conclusion='success')])
        producer = dict(id=6, name='sdk / Build and verify windows', status='in_progress', run_id=42, run_attempt=1,
                        head_sha=self.sha, runner_id=464, runner_name='windows-ci-01',
                        runner_group_name='windows-build-signing',
                        labels=['self-hosted', 'Windows', 'X64', 'build', 'windows-ci-01'])
        self.jobs = {'total_count': 2, 'jobs': [proof, producer]}
        self.paths = {
            'collaborators/alice/permission': {'permission': 'maintain', 'user': self.actor},
            'actions/runs/42': run, 'branches/main': {'commit': {'sha': self.sha}},
            'git/ref/tags/v3.1.0': {'object': {'type': 'tag', 'sha': self.tag_id}},
            'git/tags/'+self.tag_id: {'tag': 'v3.1.0', 'object': {'type': 'commit', 'sha': self.sha}},
            'actions/runs/42/attempts/1/jobs?per_page=100&page=1': self.jobs,
        }

    def admit(self, event=None, role='windows'):
        return trusted_run.admit(self.event if event is None else event, role,
                                 api=lambda path: copy.deepcopy(self.paths[path]))

    def test_shadow_producer_guards_precede_private_inputs_and_are_cleaned(self):
        from pathlib import Path
        root = Path(trusted_run.__file__).resolve().parents[2]
        sdk = (root/'.github/workflows/sdk-execute.yml').read_text()
        windows = sdk.split('  build-windows:\n', 1)[1].split('  windows-relay:\n', 1)[0]
        self.assertLess(windows.index('Verify CI-01 source and admission (shadow)'), windows.index('Stage private Windows inputs'))
        guard = windows.split('      - name: Checkout trusted producer admission control', 1)[1].split('      - name: Stage private Windows inputs', 1)[0]
        self.assertIn("startsWith(github.ref, 'refs/tags/v')", guard)
        self.assertIn('python -m tools.release.trusted_run windows', guard)
        self.assertNotIn('secrets.', guard)
        self.assertIn('$env:GITHUB_WORKSPACE/g$env:GITHUB_RUN_ID', windows)
        rn = (root/'.github/workflows/rn-execute.yml').read_text()
        native = rn.split('  native:\n', 1)[1].split('  owner:\n', 1)[0]
        self.assertLess(native.index('Check native capacity'), native.index('Verify Apple source and admission (shadow)'))
        self.assertLess(native.index('Verify Apple source and admission (shadow)'), native.index('Stage and verify pinned age'))
        self.assertIn("trusted_run apple", native)
        self.assertIn("join(GITHUB_WORKSPACE,'g' + context.runId)", native)

    def test_shadow_guards_cover_hosted_parallel_work_and_cleanup(self):
        from pathlib import Path
        root = Path(trusted_run.__file__).resolve().parents[2]/'.github/workflows'
        sdk = (root/'sdk-execute.yml').read_text()
        protocol = sdk.split('  protocol-candidate:\n', 1)[1].split('  credentials:\n', 1)[0]
        web = sdk.split('  build:\n', 1)[1].split('  validate-windows:\n', 1)[0]
        self.assertLess(protocol.index('&shadow-hosted-admission'), protocol.index('Stage locked Semantic inputs'))
        self.assertLess(web.index('*shadow-hosted-admission'), web.index('Stage private Web inputs'))
        self.assertIn("join(GITHUB_WORKSPACE,'g' + context.runId)", protocol)
        for workflow, start, stop, role in (('main-regression.yml', '  admit:\n', '  route_mac:\n', 'regression'),
                                            ('sdk-route.yml', '  hosted:\n', '  controller:\n', '$PRODUCER_ROLE')):
            body = (root/workflow).read_text().split(start,1)[1].split(stop,1)[0]
            self.assertIn("startsWith(github.ref, 'refs/tags/v')", body)
            self.assertIn('trusted_run', body)
            self.assertIn(role, body)
            self.assertIn('Control cleanup failed', body)
            self.assertNotIn('secrets.', body)
        regression = (root/'main-regression.yml').read_text()
        admit = regression.split('  admit:\n', 1)[1].split('  route_mac:\n', 1)[0]
        gate = regression.split('  gate:\n', 1)[1]
        self.assertIn('source_proof: ${{ steps.trusted_source.outputs.producer_proof }}', admit)
        self.assertIn("startsWith(github.ref, 'refs/tags/v')", admit)
        self.assertIn("github.event.inputs.publish_release == 'true'", admit)
        self.assertLess(admit.index('id: trusted_source'), admit.index('python3 -m tools.release.trusted_run regression'))
        self.assertIn('SOURCE_PROOF: ${{ needs.admit.outputs.source_proof }}', gate)

    def test_exact_admitted_source_and_host(self):
        self.assertEqual(self.admit()['run'], 42)
        self.assertEqual(self.admit()['build'], 17)

    def test_admission_retries_transient_reads_only(self):
        for error, expected in [(github_read.GitHubTransportError, 3), (github_read.GitHubTransientError, 3),
                                (github_read.GitHubResponseError, 1), (github_read.GitHubPermissionError, 1)]:
            calls = []
            def api(path):
                calls.append(path)
                raise error('sensitive')
            with self.subTest(error=error), self.assertRaises(trusted_run.AdmissionReadFailure):
                trusted_run.admit(self.event, 'windows', api=api, sleep=lambda _: None)
            self.assertEqual(calls, ['actions/runs/42'] * expected)

    def test_candidate_handoff_uses_bound_step_output_without_second_api_walk(self):
        from tools.release import exchange
        from pathlib import Path
        workflow = (Path(trusted_run.__file__).parents[2]/'.github/workflows/sdk-execute.yml').read_text()
        self.assertEqual(workflow.count('steps.hosted_admission.outputs.handoff_proof'), 2)
        self.assertEqual(workflow.count('steps.verifier_admission.outputs.handoff_proof'), 1)
        ref = 'refs/tags/v3.1.0-rc.5'
        event = self.event | dict(ref=ref, runner_name='synthetic', runner_environment='github-hosted',
                                  runner_os='Linux',workflow_ref=self.event['workflow_ref']+'-rc.5')
        for role, job in [('protocol','protocol-candidate'),('web','build'),('verify','verify-release')]:
            env = dict(AXIOM_AUTO_PRODUCER='true', AXIOM_AUTO_VERIFY='true', GITHUB_REF=ref,
                       GITHUB_JOB=job, GITHUB_EVENT_NAME='push', GITHUB_REF_PROTECTED='true',
                       AXIOM_HANDOFF_PROOF=trusted_run.handoff_proof(event,role))
            def accept():
                return exchange.automatic_verifier(env) if role == 'verify' else exchange.automatic_producer(env,role)
            with self.subTest(role=role), patch.object(trusted_run,'admit',side_effect=AssertionError), \
                    patch.object(trusted_run,'event_from_environment',return_value=event) as current:
                self.assertTrue(accept())
                for key in event:
                    current.return_value = event | {key:'different'}
                    with self.assertRaisesRegex(ValueError,'handoff-proof'):
                        accept()
                current.return_value = event
                for invalid in ['', trusted_run.handoff_proof(event,'other')]:
                    env['AXIOM_HANDOFF_PROOF'] = invalid
                    with self.assertRaisesRegex(ValueError,'handoff-proof'):
                        accept()

    def test_read_diagnostics_are_fixed_and_do_not_leak(self):
        for path, stage in [('actions/runs/42', 'run'), ('collaborators/alice/permission', 'actors'),
                            ('branches/main', 'source'), ('git/ref/tags/v3.1.0', 'tag'),
                            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1', 'jobs')]:
            for error, kind in [(github_read.GitHubPermissionError, 'permission'),
                                (github_read.GitHubTransportError, 'transport'),
                                (github_read.GitHubResponseError, 'response')]:
                def api(value):
                    if value == path:
                        raise error('sensitive fixture')
                    return copy.deepcopy(self.paths[value])
                with self.subTest(stage=stage, kind=kind), self.assertRaises(ValueError) as result:
                    trusted_run.admit(self.event, 'windows', api=api, sleep=lambda _:None)
                message = trusted_run.safe_failure(result.exception)
                self.assertEqual(message, 'Release producer admission failed at read-' + stage + '-' + kind)
                self.assertNotIn('sensitive fixture', message)

    def test_different_authorized_maintainer_can_retry_without_impersonation(self):
        bob = {'id':88, 'login':'bob', 'type':'User'}
        self.paths['collaborators/bob/permission'] = {'permission':'maintain','user':bob}
        self.paths['actions/runs/42']['triggering_actor'] = dict(bob)
        event = self.event | {'triggering_actor':'bob'}
        self.assertEqual(self.admit(event)['run'],42)
        self.paths['collaborators/bob/permission']['permission'] = 'write'
        with self.assertRaises(ValueError): self.admit(event)
        self.paths['collaborators/bob/permission']['permission'] = 'maintain'
        with self.assertRaises(ValueError): self.admit(self.event | {'triggering_actor':'carol'})
        self.paths['collaborators/bob/permission']['user']['id'] = 89
        with self.assertRaises(ValueError): self.admit(event)

    def test_config_consumer_requires_the_expected_hosted_assignment(self):
        job = self.jobs['jobs'][1]
        job.update(name='sdk / credentials', runner_id=777, runner_name='Hosted runner',
                   runner_group_name='GitHub Actions', labels=['ubuntu-24.04'])
        event = self.event | {'runner_name':'Hosted runner', 'runner_environment':'github-hosted',
                              'runner_os':'Linux', 'runner_arch':'X64'}
        self.assertEqual(self.admit(event, 'config')['run'], 42)
        job['runner_group_name'] = 'Default'
        with self.assertRaises(ValueError):
            self.admit(event, 'config')
        job.update(name='sdk / identity', runner_group_name='GitHub Actions')
        self.assertEqual(self.admit(event, 'identity')['run'], 42)
        job.update(name='sdk / source-auto / verify')
        source = event | {'control_ref':'Mostorm-Labs/axiom/.github/workflows/release-source-auto.yml@refs/heads/main'}
        self.assertEqual(self.admit(source, 'source')['run'], 42)
        with self.assertRaises(ValueError):
            self.admit(event, 'source')
        job.update(name='sdk / native-sdk / source-auto / verify')
        source = event | {'control_ref':'Mostorm-Labs/axiom/.github/workflows/release-native-source-auto.yml@refs/heads/main'}
        self.assertEqual(self.admit(source, 'native-source')['run'], 42)
        with self.assertRaises(ValueError):
            self.admit(event, 'native-source')
        job.update(name='sdk / Check release delivery')
        self.assertEqual(self.admit(event, 'handoff')['run'], 42)
        job.update(name='sdk / verify-release')
        self.assertEqual(self.admit(event, 'verify')['run'], 42)
        job.update(name='sdk / Publish verified GitHub release')
        self.assertEqual(self.admit(event, 'publisher')['run'], 42)

    def test_top_level_publication_control_requires_exact_tagged_source(self):
        job = self.jobs['jobs'][1]
        job.update(name='sdk / Publish verified GitHub release', runner_name='hosted', runner_id=9,
                   runner_group_name='GitHub Actions', labels=['ubuntu-24.04'])
        event = self.event | {'runner_name':'hosted', 'runner_environment':'github-hosted',
                              'runner_os':'Linux', 'runner_arch':'X64',
                              'control_ref':self.event['workflow_ref']}
        self.assertEqual(self.admit(event, 'publisher')['run'], 42)
        for change in ({'control_sha':'c'*40}, {'control_ref':event['workflow_ref']+'-other'}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.admit(event | change, 'publisher')
        with self.assertRaises(ValueError):
            self.admit(event, 'web')
        job['name'] = 'sdk / Notify verified release'
        self.assertEqual(self.admit(event, 'notify')['run'], 42)

    def test_authorized_manual_fresh_build_on_same_tag(self):
        self.paths['actions/runs/42']['event'] = 'workflow_dispatch'
        self.assertEqual(self.admit(self.event | {'event':'workflow_dispatch', 'dispatch_inputs': {
            'publish_release':'true', 'reviewed_sha':self.event['sha'], 'web_formal':'false',
            'web_preview':'off', 'protocol_validate':'false', 'protocol_publish':'false',
            'browser_probe_only':'false'}})['build'], 17)

    def test_later_attempt_requires_same_attempt_admission_and_assignment(self):
        self.paths['actions/runs/42']['run_attempt'] = 2
        jobs = copy.deepcopy(self.jobs)
        for job in jobs['jobs']:
            job['run_attempt'] = 2
        self.paths['actions/runs/42/attempts/2/jobs?per_page=100&page=1'] = jobs
        self.assertEqual(self.admit(self.event | {'attempt':2})['attempt'], 2)
        jobs['jobs'][0]['run_attempt'] = 1
        with self.assertRaises(ValueError):
            self.admit(self.event | {'attempt':2})

    def test_queued_run_and_missing_assignment_get_bounded_rechecks(self):
        counts = {'run':0, 'jobs':0}
        def api(path):
            value = copy.deepcopy(self.paths[path])
            if path == 'actions/runs/42':
                counts['run'] += 1
                if counts['run'] == 1: value['status'] = 'queued'
            if path == 'actions/runs/42/attempts/1/jobs?per_page=100&page=1':
                counts['jobs'] += 1
                if counts['jobs'] == 1:
                    value['jobs'][1]['runner_id'] = None
            return value
        pauses = []
        self.assertEqual(trusted_run.admit(self.event, 'windows', api=api, sleep=pauses.append)['run'], 42)
        self.assertEqual((counts['run'], counts['jobs'], pauses), (2, 2, [1, 1]))
        self.jobs['jobs'][1]['runner_id'] = None
        pauses = []
        with self.assertRaises(ValueError):
            trusted_run.admit(self.event, 'windows', api=lambda path: copy.deepcopy(self.paths[path]), sleep=pauses.append)
        self.assertEqual(pauses, [1, 1])

    def test_queued_run_requires_exact_running_assigned_job_and_safe_diagnostics(self):
        self.paths['actions/runs/42']['status'] = 'queued'
        run = lambda: trusted_run.admit(self.event, 'windows', api=lambda path: copy.deepcopy(self.paths[path]), sleep=lambda _:None)
        self.assertEqual(run()['run'], 42)
        for field, value in [('status', 'completed'), ('head_sha', 'f'*40), ('run_attempt', 2),
                             ('runner_id', 465), ('runner_name', 'other')]:
            job = self.jobs['jobs'][1]
            with self.subTest(field=field), patch.dict(job, {field:value}), self.assertRaises(ValueError):
                run()
        for status in ('completed', 'cancelled', 'waiting'):
            with patch.dict(self.paths['actions/runs/42'], {'status':status}), self.assertRaises(ValueError):
                run()
        self.assertEqual(trusted_run.safe_failure(ValueError('Untrusted release run')),
                         'Release producer admission failed at run-metadata')
        self.assertEqual(trusted_run.safe_failure(ValueError('sensitive fixture')),
                         'Release producer admission failed at source-or-api')

    def test_same_tag_retry_with_new_main_control_accepts_only_exact_active_source(self):
        main = 'f' * 40
        self.paths['branches/main']['commit']['sha'] = main
        self.paths['actions/runs/42']['status'] = 'queued'
        self.paths['actions/runs/42']['event'] = 'workflow_dispatch'
        self.paths['compare/'+self.sha+'...'+main+'?per_page=1'] = {
            'status':'ahead', 'base_commit':{'sha':self.sha}, 'merge_base_commit':{'sha':self.sha}}
        event = self.event | {'event':'workflow_dispatch', 'control_sha':main,
                 'dispatch_inputs':{'publish_release':'true', 'reviewed_sha':self.sha},
                 'runner_name':'hosted', 'runner_environment':'github-hosted',
                 'runner_os':'Linux', 'runner_arch':'X64'}
        job = self.jobs['jobs'][1]
        job.update(name='sdk / Build and verify web', runner_name='hosted', runner_id=9,
                   runner_group_name='GitHub Actions', labels=['ubuntu-24.04'])
        run = lambda ev, role: trusted_run.admit(ev, role, api=lambda path:copy.deepcopy(self.paths[path]), sleep=lambda _:None)
        self.assertEqual(run(event, 'web')['sha'], self.sha)
        for change in ({'sha':'e'*40}, {'control_sha':'e'*40},
                       {'dispatch_inputs':{'publish_release':'true','reviewed_sha':'e'*40}},
                       {'runner_name':'other'}):
            with self.subTest(change=change), self.assertRaises((ValueError, KeyError)):
                run(event | change, 'web')
        job['name'] = 'sdk / native-sdk / source-auto / verify'
        native = event | {'control_ref':'Mostorm-Labs/axiom/.github/workflows/release-native-source-auto.yml@refs/heads/main'}
        self.assertEqual(run(native, 'native-source')['sha'], self.sha)

    def test_recorded_252_same_tag_with_new_control_is_isolated_and_fail_closed(self):
        # Public run identity from Build 252; API responses below are synthetic.
        sha = '089070f23af15765d5c68cb00df914ecc040537e'
        control = '416eac74562d42c0f3ee5cb02bb8fdc66d7bad46'
        ref = 'refs/tags/v2.12.3'
        run_id = 52806796455
        run = copy.deepcopy(self.paths['actions/runs/42'])
        run.update(id=run_id, run_number=252, head_sha=sha, head_branch='v2.12.3',
                   event='workflow_dispatch', status='queued')
        jobs = copy.deepcopy(self.jobs)
        for job in jobs['jobs']:
            job.update(run_id=run_id, head_sha=sha)
        jobs['jobs'][1].update(name='sdk / Build and verify web', runner_name='hosted', runner_id=9,
                               runner_group_name='GitHub Actions', labels=['ubuntu-24.04'])
        paths = {
            'actions/runs/'+str(run_id):run,
            'branches/main':{'commit':{'sha':control}},
            'compare/'+sha+'...'+control+'?per_page=1':{'status':'ahead','base_commit':{'sha':sha},
                                                       'merge_base_commit':{'sha':sha}},
            'git/ref/tags/v2.12.3':{'object':{'type':'tag','sha':self.tag_id}},
            'git/tags/'+self.tag_id:{'tag':'v2.12.3','object':{'type':'commit','sha':sha}},
            'collaborators/alice/permission':self.paths['collaborators/alice/permission'],
            f'actions/runs/{run_id}/attempts/1/jobs?per_page=100&page=1':jobs,
        }
        event = self.event | dict(sha=sha, ref=ref, workflow_sha=sha,
            workflow_ref='Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+ref,
            control_sha=control, event='workflow_dispatch', run_id=run_id, build=252,
            runner_name='hosted', runner_environment='github-hosted', runner_os='Linux', runner_arch='X64',
            dispatch_inputs={'publish_release':'true','reviewed_sha':sha})
        def admit(change=None):
            return trusted_run.admit(event | (change or {}), 'web',
                api=lambda path:copy.deepcopy(paths[path]), sleep=lambda _:None)
        self.assertEqual(admit()['sha'], sha)
        for change in ({'sha':'e'*40}, {'workflow_sha':'e'*40}, {'control_sha':'e'*40},
                       {'dispatch_inputs':{'publish_release':'true','reviewed_sha':'e'*40}}):
            with self.subTest(change=change), self.assertRaises((ValueError, KeyError)):
                admit(change)
        with patch.dict(jobs['jobs'][1], {'run_attempt':2}), self.assertRaises(ValueError):
            admit()

    def test_manual_ci01_recheck_loads_same_main_control_and_accepts_exact_queued_run(self):
        from pathlib import Path
        workflow = (Path(__file__).resolve().parents[3] / '.github/workflows/sdk-execute.yml').read_text()
        windows = workflow.split('  build-windows:\n', 1)[1].split('  windows-relay:\n', 1)[0]
        self.assertIn('ref: ${{ fromJSON(toJSON(job)).workflow_sha }}', windows)
        self.assertIn('CONTROL_SHA=$env:CONTROL_SHA', windows)
        admission = windows.split('      - &admit\n', 1)[1].split('      - name:', 1)[0]
        self.assertIn('Push-Location "$env:AXIOM_WINDOWS_RUN_ROOT/g$env:GITHUB_RUN_ID"', admission)
        self.assertIn('python -m tools.release.trusted_run windows', admission)
        self.assertGreaterEqual(windows.count('- *admit'), 3)
        self.paths['actions/runs/42']['status'] = 'queued'
        self.paths['actions/runs/42']['event'] = 'workflow_dispatch'
        event = self.event | {'event':'workflow_dispatch',
                'dispatch_inputs':{'publish_release':'true','reviewed_sha':self.sha}}
        run = lambda e: trusted_run.admit(e, 'windows', api=lambda path:copy.deepcopy(self.paths[path]), sleep=lambda _:None)
        self.assertEqual(run(event)['run'], 42)
        with self.assertRaises(ValueError):
            run(event | {'dispatch_inputs':{'publish_release':'true','reviewed_sha':'f'*40}})
        with patch.dict(self.jobs['jobs'][1], {'runner_id':465}), self.assertRaises(ValueError):
            run(event)

    def test_main_can_advance_when_source_and_control_are_ancestors(self):
        main = 'f'*40
        self.paths['branches/main']['commit']['sha'] = main
        key = 'compare/'+self.sha+'...'+main+'?per_page=1'
        self.paths[key] = {'status':'ahead', 'base_commit':{'sha':self.sha}, 'merge_base_commit':{'sha':self.sha}}
        self.assertEqual(self.admit()['sha'], self.sha)
        self.paths[key]['merge_base_commit']['sha'] = 'c'*40
        with self.assertRaises(ValueError):
            self.admit()

    def test_unauthorized_source_missing_proof_and_wrong_host_fail(self):
        for key, value in [('event','pull_request'), ('actor_id', False), ('triggering_actor','other'),
                           ('ref','refs/heads/main'), ('attempt',2), ('control_sha','bad'),
                           ('runner_name','windows-ci-02')]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.admit(self.event | {key:value})
        for path, mutate in [
            ('collaborators/alice/permission', lambda p: p.update(permission='write')),
            ('actions/runs/42', lambda p: p.update(status='completed')),
            ('git/tags/'+self.tag_id, lambda p: p['object'].update(sha='f'*40)),
            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1', lambda p: p['jobs'][0].update(conclusion='failure')),
            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1', lambda p: p['jobs'][1].update(runner_id=465)),
            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1', lambda p: p.update(total_count=3)),
        ]:
            old = copy.deepcopy(self.paths[path])
            mutate(self.paths[path])
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.admit()
            self.paths[path] = old

    def test_entrypoint_binds_environment_and_outputs_only_proof(self):
        import json
        import tempfile
        from pathlib import Path
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as directory:
            event_path = Path(directory)/'event.json'
            output = Path(directory)/'output'
            event_path.write_text(json.dumps({'deleted':False, 'forced':False}))
            e = self.event
            env = dict(GITHUB_EVENT_PATH=str(event_path), GITHUB_EVENT_NAME=e['event'],
                       GITHUB_REPOSITORY=e['repository'], GITHUB_REPOSITORY_ID=str(e['repository_id']),
                       GITHUB_SHA=e['sha'], GITHUB_REF=e['ref'], GITHUB_WORKFLOW_SHA=e['workflow_sha'],
                       GITHUB_WORKFLOW_REF=e['workflow_ref'], CONTROL_SHA=e['control_sha'], CONTROL_REF=e['control_ref'],
                       GITHUB_ACTOR=e['actor'], GITHUB_ACTOR_ID=str(e['actor_id']), GITHUB_TRIGGERING_ACTOR=e['triggering_actor'],
                       GITHUB_RUN_ID=str(e['run_id']), GITHUB_RUN_ATTEMPT=str(e['attempt']),
                       GITHUB_RUN_NUMBER=str(e['build']), RUNNER_NAME=e['runner_name'], RUNNER_ENVIRONMENT=e['runner_environment'],
                       RUNNER_OS=e['runner_os'], RUNNER_ARCH=e['runner_arch'], GH_TOKEN='synthetic',
                       GITHUB_OUTPUT=str(output))
            with patch('tools.release.github_read.GitHubRead') as reader:
                reader.return_value.api.side_effect = lambda path: copy.deepcopy(self.paths[path])
                trusted_run.main('windows', env)
            proof = json.loads(output.read_text().removeprefix('producer_proof='))
            self.assertEqual((proof['run'], proof['build']), (42,17))
            self.assertNotIn('synthetic', output.read_text())
            event_path.write_text('{}')
            with self.assertRaises(ValueError):
                trusted_run.event_from_environment(env)

    def test_hosted_roles_require_github_linux_assignment(self):
        for role, (name, control) in trusted_run.HOSTED.items():
            event = self.event | {'runner_name':'GitHub Actions 23', 'runner_environment':'github-hosted',
                                  'runner_os':'Linux', 'runner_arch':'X64',
                                  'control_ref':'Mostorm-Labs/axiom/.github/workflows/'+control+'@refs/heads/main'}
            self.jobs['jobs'][1].update(name=name, runner_id=1001, runner_name='GitHub Actions 23',
                                        runner_group_name='GitHub Actions', labels=['ubuntu-24.04'])
            with self.subTest(role=role):
                self.assertEqual(self.admit(event, role)['run'], 42)
                with self.assertRaises(ValueError):
                    self.admit(event | {'runner_environment':'self-hosted'}, role)
                with self.assertRaises(ValueError):
                    self.admit(event | {'runner_name':'other'}, role)

    def test_apple_assignment_requires_exact_host_and_control(self):
        event = self.event | {'runner_name':'mac-ci-arm64-03-Gin',
                              'control_ref':'Mostorm-Labs/axiom/.github/workflows/rn-execute.yml@refs/heads/main'}
        self.jobs['jobs'][1].update(name='sdk / native-sdk / native (apple)', runner_id=666,
                                    runner_name='mac-ci-arm64-03-Gin', runner_group_id=1, runner_group_name='Default',
                                    labels=['self-hosted','macOS','ARM64','mac-ci-arm64-03'])
        self.assertEqual(self.admit(event, 'apple')['run'], 42)
        self.jobs['jobs'][1]['runner_group_name'] = 'default'
        self.assertEqual(self.admit(event, 'apple')['run'], 42)
        for field, value in [('runner_group_id', 2), ('runner_group_id', None), ('runner_group_id', True),
                             ('runner_group_name', 'DEFAULT'), ('runner_id', 490),
                             ('labels', ['self-hosted', 'macOS', 'ARM64'])]:
            with self.subTest(field=field), patch.dict(self.jobs['jobs'][1], {field:value}), self.assertRaises(ValueError):
                self.admit(event, 'apple')
        with self.assertRaises(ValueError):
            self.admit(event | {'runner_name':'mac-ci-arm64-02'}, 'apple')


if __name__ == '__main__':
    unittest.main()
