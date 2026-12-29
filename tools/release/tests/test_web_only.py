"""Offline checks for the single protected Web dispatch."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.release import web_only as w
from tools.release.tests import test_exchange as fixture
from tools.release.tests import test_registry_preflight


class WebOnly(unittest.TestCase):
    def test_binding(self):
        env = dict(fixture.ENV, GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_REF=w.REF,
                   GITHUB_WORKFLOW_REF=w.REPO + '/.github/workflows/sdk-preview-release.yml@' + w.REF,
                   GITHUB_JOB='web', GITHUB_ACTOR='luckievan', GITHUB_TRIGGERING_ACTOR='luckievan',
                   WEB_AUTHORIZATION=fixture.SHA + '/tree/' + fixture.RUN)
        with patch.dict(os.environ, env, clear=True), patch.object(w, 'read_identity', return_value={'version': w.VERSION}), \
                patch.object(subprocess, 'check_output', side_effect=lambda args, **kw: 'tree' if 'tree' in args[-1] else fixture.SHA), \
                patch.object(subprocess, 'run'):
            self.assertEqual(w.context()['run'], fixture.RUN)
            for key in ('GITHUB_SHA', 'GITHUB_REF', 'GITHUB_REF_PROTECTED', 'GITHUB_RUN_ATTEMPT', 'GITHUB_RUN_ID',
                        'GITHUB_ACTOR', 'GITHUB_TRIGGERING_ACTOR', 'AXIOM_BUILD_NUMBER', 'WEB_AUTHORIZATION'):
                with self.subTest(key=key), patch.dict(os.environ, {key: '2'}), self.assertRaises(ValueError):
                    w.context()

    def test_require_dedicated_environment(self):
        path = 'environments/' + w.ENVIRONMENT
        env = dict(name=w.ENVIRONMENT, can_admins_bypass=False,
                   deployment_branch_policy=dict(protected_branches=False, custom_branch_policies=True),
                   protection_rules=[dict(type='required_reviewers', reviewers=[1], prevent_self_review=True)])
        rule = dict(type='branch', name=w.BRANCH)
        data = {path: env, path + '/deployment-branch-policies': dict(total_count=1, branch_policies=[rule]),
                'rules/branches/web-release%2F2.12.0?per_page=100': [dict(type=t) for t in ('creation','update','deletion')],
                'git/matching-refs/tags/v2.12.0': []}
        with patch.object(w, 'api', side_effect=data.__getitem__):
            w.controls()
            for obj, delta in ((env, dict(can_admins_bypass=True)), (rule, dict(name='main')),
                               (env['protection_rules'][0], dict(reviewers=[]))):
                with patch.dict(obj, delta), self.assertRaises(ValueError):
                    w.controls()

    def test_web_coordinate_only(self):
        f = test_registry_preflight.RegistryTests()
        f.setUp()
        path = '/@mostorm%2faxiom'
        package = f.responses[path][1]
        package['dist-tags'] = {'latest': '2.3.0'}
        f.responses[path + '/' + w.VERSION] = (404, {'error': "this version doesn't exist: " + w.VERSION})
        with patch.object(w.registry, 'get', side_effect=f.responses.__getitem__) as get:
            self.assertEqual(w.available(), package['dist-tags'])
            self.assertFalse(any('protocol' in call.args[0] for call in get.call_args_list))
            for version in (w.VERSION, '2.13.0'):
                with patch.dict(package['versions'], {version: {}}), self.assertRaises(ValueError):
                    w.available()

    def test_lost_response_never_retries_or_repackages(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            tarball = folder / f'mostorm-axiom-{w.VERSION}.tgz'
            tarball.write_bytes(b'fixture')
            context = dict(version=w.VERSION)
            receipt = dict(context, integrity=w.web.digest(tarball), archive=w.web.sha256(tarball))
            (folder / 'verified.json').write_text(json.dumps(receipt))
            with patch.object(w, 'DIRECTORY', folder), patch.object(w, 'ARCHIVE', tarball), \
                    patch.object(w, 'available', return_value={}), patch.object(w.web, 'ROOT', folder), \
                    patch.object(w.web, 'command', side_effect=TimeoutError) as put, \
                    patch.object(w.web, 'download', side_effect=ConnectionError) as get:
                cli = folder / '.deps/node/lib/node_modules/npm/bin/npm-cli.js'
                cli.parent.mkdir(parents=True)
                cli.touch()
                with patch.object(w.shutil, 'which', return_value=str(cli)), self.assertRaises(ConnectionError):
                    w.publish(context)
                put.assert_called_once()
                get.assert_called_once()
                tarball.write_bytes(b'changed')
                with self.assertRaises(ValueError):
                    w.publish(context)
                put.assert_called_once()
