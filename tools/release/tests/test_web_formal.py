"""Offline-only checks of the generic formal Web path."""
import copy
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.release import web_formal as w
from tools.release.tests import test_registry_preflight, test_version_release


class FormalWeb(unittest.TestCase):
    def setUp(self):
        self.sha = 'a' * 40
        self.env = dict(GITHUB_REPOSITORY=w.REPO, GITHUB_REPOSITORY_ID='1306396623',
            GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_REF='refs/heads/main', GITHUB_REF_PROTECTED='true',
            GITHUB_RUN_ATTEMPT='1', GITHUB_ACTOR='luckievan', GITHUB_TRIGGERING_ACTOR='luckievan',
            GITHUB_ACTOR_ID='555', GITHUB_SHA=self.sha, GITHUB_WORKFLOW_SHA=self.sha, CONTROL_SHA=self.sha,
            GITHUB_WORKFLOW_REF=w.REPO + '/' + w.WORKFLOW + '@refs/heads/main',
            CONTROL_REF=w.REPO + '/.github/workflows/web-formal.yml@refs/heads/main',
            RUNNER_ENVIRONMENT='github-hosted', RUNNER_OS='Linux', RUNNER_ARCH='X64',
            GITHUB_RUN_ID='123', GITHUB_RUN_NUMBER='45', GITHUB_JOB='web', AXIOM_BUILD_NUMBER='45')
        self.inputs = dict(web_formal=True, reviewed_sha=self.sha, web_preview='off')
        self.c = dict(sha=self.sha, tree='e'*40, run='123', build='45', version='3.1.0', actor=555)

    def test_context_rejects_non_main_other_mode_and_untrusted_runs(self):
        def git(args, **kwargs):
            return 'e'*40 if args[-1] == 'HEAD^{tree}' else self.sha
        with patch.object(w, 'read_identity', return_value=dict(version='3.1.0', buildNumber=0)), \
             patch.object(subprocess, 'check_output', side_effect=git), patch.object(subprocess, 'run'):
            self.assertEqual(w.context(self.env, {'inputs': self.inputs}), self.c)
            for key, value in [('GITHUB_REF', 'refs/tags/v3.1.0'), ('GITHUB_REF_PROTECTED', 'false'),
                               ('GITHUB_RUN_ATTEMPT', '2'), ('CONTROL_SHA', 'b'*40),
                               ('GITHUB_TRIGGERING_ACTOR', 'other'), ('AXIOM_BUILD_NUMBER', '1')]:
                with self.subTest(key=key), self.assertRaises(ValueError):
                    w.context(dict(self.env, **{key: value}), {'inputs': self.inputs})
            for key, value in [('web_formal', False), ('reviewed_sha', 'b'*40), ('web_preview', 'publish'),
                               ('web_only', 'proof'), ('publish_release', True), ('protocol_publish', True)]:
                with self.subTest(key=key), self.assertRaises(ValueError):
                    w.context(self.env, {'inputs': dict(self.inputs, **{key: value})})

    def fixture(self):
        f = test_version_release.GenericVersionEvidence()
        f.setUp()
        d = copy.deepcopy(f.paths)
        d['branches/main'] = {'commit': {'sha': self.sha}}
        d['actions/runs/123'] = dict(id=123, run_number=45, path=w.WORKFLOW, event='workflow_dispatch',
            head_sha=self.sha, head_branch='main', run_attempt=1, repository={'id': 1306396623},
            head_repository={'id': 1306396623}, actor={'login':'luckievan','id':555},
            triggering_actor={'login':'luckievan','id':555})
        d['collaborators/luckievan/permission'] = dict(permission='admin',
            user=dict(id=555, login='luckievan', type='User'))
        d['environments/' + w.ENVIRONMENT] = dict(name=w.ENVIRONMENT, can_admins_bypass=False,
            deployment_branch_policy=dict(protected_branches=False, custom_branch_policies=True),
            protection_rules=[dict(type='branch_policy')])
        d['environments/' + w.ENVIRONMENT + '/deployment-branch-policies?per_page=100'] = dict(
            total_count=2, branch_policies=[dict(type='tag', name='v*'), dict(type='branch', name='main')])
        d['git/matching-refs/tags/v3.1.0?per_page=100'] = []
        d['releases?per_page=100'] = []
        return d

    def authorize(self, data):
        with patch.object(w.tag_admission, 'version_scope_verified', return_value=True), \
             patch.object(w.version_scope, 'validate_checkout'), \
             patch.object(w.registry, 'coordinates', return_value={w.web.WEB:'3.1.0'}), \
             patch.object(subprocess, 'check_output', return_value=b'{"version":"3.0.0"}'):
            w.authorize(self.c, self.env, read=lambda path: copy.deepcopy(data[path]))

    def test_authorization_checks_version_evidence_and_rejects_tag_release_or_drift(self):
        data = self.fixture()
        self.authorize(data)
        for path, value in [
            ('git/matching-refs/tags/v3.1.0?per_page=100', [{'ref':'refs/tags/v3.1.0'}]),
            ('releases?per_page=100', [{'tag_name':'v3.1.0'}]),
            ('branches/main', {'commit':{'sha':'f'*40}}),
        ]:
            changed = copy.deepcopy(data)
            changed[path] = value
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.authorize(changed)
        data['pulls/12']['merge_commit_sha'] = 'f'*40
        with self.assertRaises(ValueError):
            self.authorize(data)

    def test_coordinate_only_rejects_occupied_and_latest_regression(self):
        f = test_registry_preflight.RegistryTests()
        f.setUp()
        path = '/@mostorm%2faxiom'
        package = f.responses[path][1]
        package['dist-tags'] = {'latest':'2.3.0'}
        f.responses[path+'/3.1.0'] = (404, {'error':"this version doesn't exist: 3.1.0"})
        with patch.object(w.registry, 'get', side_effect=f.responses.__getitem__) as get:
            self.assertEqual(w.available('3.1.0'), {'latest':'2.3.0'})
            self.assertFalse(any('protocol' in call.args[0] for call in get.call_args_list))
            for version in ('3.1.0', '3.2.0'):
                with patch.dict(package['versions'], {version:{}}), self.assertRaises(ValueError):
                    w.available('3.1.0')

    def test_publish_success_readback_and_unknown_write_never_retry(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            archive = folder / 'archive.zip'
            tarball = folder / 'mostorm-axiom-3.1.0.tgz'
            archive.write_bytes(b'zip')
            tarball.write_bytes(b'tar')
            receipt = dict(self.c, integrity=w.web.digest(tarball), archive=w.web.sha256(archive))
            (folder / 'verified.json').write_text(json.dumps(receipt))
            cli = folder / '.deps/node/lib/node_modules/npm/bin/npm-cli.js'
            cli.parent.mkdir(parents=True)
            cli.touch()
            with patch.dict(os.environ, VERIFIED_WEB_RECEIPT=w.web.sha256(folder/'verified.json')), \
                 patch.object(w, 'DIRECTORY', folder), patch.object(w, 'ARCHIVE', archive), \
                 patch.object(w.web, 'ROOT', folder), patch.object(w.shutil, 'which', return_value=str(cli)), \
                 patch.object(w, 'available', return_value={'latest':'3.0.0'}), \
                 patch.object(w.web, 'command') as put, patch.object(w.web, 'download') as get, \
                 patch.object(w.web, 'consume') as consume, patch.object(w.registry, 'get',
                     return_value=(200, {'dist-tags':{'latest':'3.1.0'}})):
                w.publish(self.c)
                put.assert_called_once()
                get.assert_called_once()
                consume.assert_called_once()
                put.reset_mock()
                put.side_effect = TimeoutError
                get.side_effect = ConnectionError
                with self.assertRaises(ConnectionError):
                    w.publish(self.c)
                put.assert_called_once()
                with patch.dict(os.environ, VERIFIED_WEB_RECEIPT='0'*64), self.assertRaises(ValueError):
                    w.publish(self.c)
                put.assert_called_once()


if __name__ == '__main__':
    unittest.main()
