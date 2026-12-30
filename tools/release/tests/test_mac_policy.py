"""Exercise the routing controllers without dispatch, network, or credentials."""
import hashlib
import io
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch, Mock

from tools.release import portable_delivery as store

with patch.object(sys, 'path', [str(Path(__file__).resolve().parents[3]/'.github/routing'), *sys.path]):
    import mac_policy as policy
    import sdk_route as queue


class MacPolicy(TestCase):
    targets = {'02', '03', 'hosted'}
    env = dict(PUBLISH='true', PROTECTED='true', GITHUB_RUN_ATTEMPT='1',
               CAPABLE='02,03,hosted', MODE='auto', GITHUB_RUN_ID='12',
               STORE_URL='https://store.invalid', STORAGE='true',
               NOTIFY='true', NPM='true')

    def test_candidates_and_capability_filter(self):
        for target in self.targets:
            self.assertEqual(policy.plan(self.env | dict(MODE=target)), target)
            self.assertEqual(policy.choose('auto', {target}, 1), target)
            with self.assertRaises(ValueError):
                policy.choose(target, self.targets-{target}, 1)
        self.assertEqual(policy.plan(self.env), 'hosted')
        self.assertEqual(policy.plan(self.env | dict(GITHUB_RUN_ID='13')), 'pool')
        self.assertEqual(policy.selector('hosted'), 'macos-15')
        self.assertEqual(policy.selector('pool')['labels'], ['self-hosted', 'macOS', 'ARM64'])
        for host in ['02','03']:
            self.assertIn(policy.LABELS[host], policy.selector(host)['labels'])

    def test_sealed_tag_keeps_linux_coordinator_without_storage_service(self):
        env = dict(self.env, SEALED='true', MODE='hosted', CAPABLE='hosted', HANDOFF='true',
                   STORE_URL='', STORAGE='false')
        self.assertEqual(policy.plan(env), 'hosted')
        for mode, allowed, target in [('02','02','02'),('03','03','03'),('local-first','02,03','pool')]:
            chosen = env | dict(MODE=mode, CAPABLE=allowed)
            self.assertEqual(policy.plan(chosen), 'hosted')
            self.assertEqual(policy.apple_target(chosen), target)
        for change in (dict(MODE='auto'), dict(CAPABLE='hosted,02'), dict(MODE='03', CAPABLE='02'),
                       dict(MODE='local-first', CAPABLE='02,03,hosted'), dict(PROTECTED='false'),
                       dict(HANDOFF='false'), dict(NPM='false'), dict(GITHUB_RUN_ATTEMPT='2')):
            with self.assertRaises(ValueError):
                policy.plan(env | change)

    def test_reviewed_manual_preserves_transfer_and_separate_producer(self):
        for mode, allowed, target in [('02','02','02'),('03','03','03'),('local-first','02,03','pool')]:
            env = dict(self.env, FULL_RELEASE='true', REVIEWED_FULL='true', MODE=mode, CAPABLE=allowed)
            self.assertEqual(policy.plan(env), 'hosted')
            self.assertEqual(policy.apple_target(env), target)
            self.assertEqual(policy.apple_target(dict(env, PUBLISH='false', CHECK_POLICY=mode)), target)
            for key in ('PROTECTED','STORAGE','NPM','NOTIFY','REVIEWED_FULL'):
                with self.assertRaises(ValueError):
                    policy.plan(dict(env, **{key:'false'}))

    def test_unreviewed_full_manual_publication_cannot_select_local(self):
        env = dict(self.env, FULL_RELEASE='true', MODE='hosted', CAPABLE='hosted')
        self.assertEqual(policy.plan(env), 'hosted')
        for change in (dict(MODE='auto'), dict(CAPABLE='02,hosted'), dict(MODE='02', CAPABLE='02')):
            with self.assertRaises(ValueError):
                policy.plan(env | change)

    def test_linux_storage_modes_pin_hosted_ubuntu_while_keeping_protection(self):
        # protocol_publish and web_preview=publish keep formal protection/storage checks, pin Ubuntu coordinator,
        # and preserve local Mac validation target (02/03/pool) for G0/G1 instead of forcing macos-15.
        for mode, allowed, expected_val in [('02', '02', '02'), ('03', '03', '03'), ('local-first', '02,03', 'pool')]:
            pub = dict(self.env, MODE=mode, CAPABLE=allowed, LINUX_STORAGE='true')
            self.assertEqual(policy.plan(pub), 'hosted')
            self.assertEqual(policy.validation_target(pub), expected_val)
        pub = dict(self.env, MODE='02', CAPABLE='02', LINUX_STORAGE='true')
        for key in ('PROTECTED', 'STORAGE', 'NPM', 'NOTIFY', 'STORE_URL'):
            with self.assertRaises(ValueError):
                policy.plan(pub | {key: ''})
        # protocol_validate (PUBLISH=false) also resolves to hosted when LINUX_STORAGE=true.
        val = dict(self.env, PUBLISH='false', MODE='03', LINUX_STORAGE='true')
        self.assertEqual(policy.plan(val), 'hosted')

    def test_fail_before_publication(self):
        for key in ['CAPABLE','PROTECTED','NPM','STORAGE','NOTIFY','STORE_URL']:
            with self.subTest(key=key), self.assertRaises(ValueError):
                policy.plan(self.env | {key:''})
        for change in [dict(GITHUB_RUN_ATTEMPT='2'), dict(MODE='unexpected'), dict(CAPABLE='490')]:
            with self.assertRaises(ValueError):
                policy.plan(self.env | change)

    def exercise(self, policy_name, results, strict='false'):
        sha = 'a'*40
        env = dict(GITHUB_RUN_ID='12', GITHUB_REPOSITORY=queue.REPO, GITHUB_RUN_ATTEMPT='1',
                   GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_SHA=sha, GITHUB_REF='refs/heads/main',
                   GITHUB_REF_NAME='main', GITHUB_REF_PROTECTED='true', GITHUB_WORKFLOW_SHA=sha,
                   CONTROL_SHA=sha, CONTROL_REF=f'{queue.REPO}/.github/workflows/sdk-route.yml@refs/heads/main',
                   GITHUB_WORKFLOW_REF=f'{queue.REPO}/.github/workflows/sdk-preview-release.yml@refs/heads/main',
                   ROLE='owner', BUILD='4', CADENCE='NIGHTLY', PREVIEW='false', POLICY=policy_name, FORMAL=strict)
        with TemporaryDirectory() as temp, patch.dict(sys.modules, mac_policy=policy), \
                patch.object(queue,'api',return_value={'workflow_run_id':1,'status':'completed','conclusion':'cancelled','sha':sha}), \
                patch.object(queue,'verify_source'), patch.object(queue,'watch',side_effect=results) as watch:
            output = Path(temp)/'route'
            queue.route(env | dict(GITHUB_OUTPUT=str(output)))
            return [call.args[2] for call in watch.call_args_list], output.read_text().splitlines()[0]

    def test_available_busy_offline_and_race(self):
        for result in ('490','666'):
            self.assertEqual(self.exercise('pool',[result]), (['local'],'owner='+result))
        self.assertEqual(self.exercise('hosted',['hosted']), (['hosted'],'owner=hosted'))
        self.assertEqual(self.exercise('pool',[False,'hosted']), (['local','hosted'],'owner=hosted'))
        with self.assertRaisesRegex(RuntimeError,'No successful'):
            self.exercise('02',[False],'true')
        with self.assertRaisesRegex(RuntimeError,'assigned failure'):
            self.exercise('pool',[RuntimeError('assigned failure')])

    def test_explicit_hosted_owner_and_release_checks_never_dispatch_local(self):
        sha = 'a'*40
        for role in ('owner', 'g0', 'g1'):
            env = dict(GITHUB_RUN_ID='12', GITHUB_REPOSITORY=queue.REPO, GITHUB_RUN_ATTEMPT='1',
                       GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_SHA=sha, GITHUB_REF='refs/tags/v1.2.3',
                       GITHUB_REF_NAME='v1.2.3', GITHUB_REF_PROTECTED='true', GITHUB_WORKFLOW_SHA=sha,
                       CONTROL_SHA=sha, CONTROL_REF=f'{queue.REPO}/.github/workflows/sdk-route.yml@refs/heads/main',
                       GITHUB_WORKFLOW_REF=f'{queue.REPO}/.github/workflows/sdk-preview-release.yml@refs/tags/v1.2.3',
                       ROLE=role, BUILD='4', CADENCE='RELEASE', PREVIEW='false', POLICY='hosted', FORMAL='true')
            with self.subTest(role=role), patch.dict(sys.modules, mac_policy=policy), \
                    patch.object(queue,'api',return_value={'workflow_run_id':1,'sha':sha}) as api, \
                    patch.object(queue,'verify_source'), patch.object(queue,'watch',return_value=False):
                with self.assertRaisesRegex(RuntimeError, 'No successful'):
                    queue.route(env)
                dispatches = [call.args[1] for call in api.call_args_list if len(call.args)>1]
                self.assertEqual(len(dispatches), 1)
                self.assertEqual(dispatches[0]['inputs']['lane'], 'hosted')
                self.assertEqual(dispatches[0]['inputs']['target'], 'hosted')

    def test_private_store_rejects_anonymous_requests_and_redirects(self):
        with TemporaryDirectory() as temp, patch.dict(os.environ, AXIOM_STORE_URL='https://store.invalid/releases',
                AXIOM_STORE_TOKEN=''), patch.object(store.http.client, 'HTTPSConnection') as https:
            path = Path(temp)/'candidate.tgz'
            args = ('GET', path, '42', 'a'*40, 'protocol', 'b'*64)
            with self.assertRaises(ValueError):
                store.transfer(*args)
            https.assert_not_called()
            os.environ['AXIOM_STORE_TOKEN'] = 'synthetic'
            for url in ['http://store.invalid/releases', 'https://store.invalid/releases?token=ignored']:
                with patch.dict(os.environ, AXIOM_STORE_URL=url), self.assertRaises(ValueError):
                    store.transfer(*args)
            https.assert_not_called()
            conn = https.return_value
            conn.getresponse.return_value.status = 307
            with self.assertRaises(RuntimeError):
                store.transfer(*args)
            self.assertEqual(conn.request.call_count, 1)
            self.assertEqual(conn.request.call_args.args, ('GET', '/releases/42/'+'a'*40+'/protocol/candidate.tgz'))
            self.assertFalse(path.exists())

    def test_private_transfer_create_only_and_verified_read(self):
        data = b'fixture'
        connection = Mock()
        with TemporaryDirectory() as temp, patch.dict(os.environ, AXIOM_STORE_URL='https://store.invalid/releases',
                AXIOM_STORE_TOKEN='test-only'), patch.object(store.http.client,'HTTPSConnection',return_value=connection):
            path = Path(temp)/'candidate.tgz'
            path.write_bytes(data)
            args = (path,'42','a'*40,'protocol')
            connection.getresponse.return_value.status = 201
            store.transfer('PUT',*args)
            self.assertEqual(connection.request.call_args.args[3]['If-None-Match'],'*')
            for status in [302,403,412]:
                connection.getresponse.return_value.status = status
                with self.assertRaises(RuntimeError):
                    store.transfer('PUT',*args)
            path.unlink()
            for digest in ['0'*64,hashlib.sha256(data).hexdigest()]:
                response = io.BytesIO(data)
                response.status = 200
                connection.getresponse.return_value = response
                if digest.startswith('0000'):
                    with self.assertRaises(ValueError):
                        store.transfer('GET',*args,digest)
                    self.assertFalse(path.exists())
                else:
                    store.transfer('GET',*args,digest)
                    self.assertEqual(path.read_bytes(),data)
            with self.assertRaises(ValueError):
                store.transfer('PUT',Path(temp)/'key.pem','42','a'*40,'protocol')
