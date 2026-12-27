"""Only local pack/install with synthetic files. No registry, tokens or npm config."""
from contextlib import ExitStack
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release import web_first as web
from tools.release.tests import test_exchange, test_npm_publish, test_registry_preflight


class WebFirst(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        for owner in (web.registry, web.local_delivery):
            stack.enter_context(patch.object(owner, 'release_plan', return_value={'reactNative', 'mcp'}))
        self.root = Path(stack.enter_context(tempfile.TemporaryDirectory())).resolve()
        self.output = self.root / 'output'
        fixture = test_registry_preflight.RegistryTests()
        fixture.setUp()
        self.version = fixture.packages[web.WEB]
        self.data = fixture.responses
        self.path = '/@mostorm%2faxiom'
        self.exact = self.path + '/' + self.version
        self.archive = test_npm_publish.NpmPublicationTest().archive(
            self.root, metadata={'buildNumber': 123}, revision=test_exchange.SHA, extra={
                'axiom.mjs': (f"export const SDK_VERSION='{self.version}.123', SDK_SEMVER='{self.version}', "
                              "SDK_BUILD_NUMBER=123; export function createRuntime(){}").encode()})
        stack.enter_context(patch.dict(os.environ, test_exchange.ENV, clear=True, PATH=os.environ['PATH'],
                                       RUNNER_ARCH='X64', GITHUB_ACTOR='luckievan', GITHUB_TRIGGERING_ACTOR='luckievan',
                                       GITHUB_OUTPUT=str(self.output), GITHUB_JOB='publish-web-first',
                                       FIRST_PUBLISH=fixture.first, NODE_AUTH_TOKEN='fixture', WEB_PACKET='42:' + '1'*64))
        files = dict.fromkeys(web.local_delivery.ROLES['web'], 'b'*64)
        files[web.ARCHIVE] = web.sha256(self.archive)
        from tools.release.candidate import contract
        os.environ['WEB_RECEIPT'] = json.dumps(dict(web.local_delivery.identity(), role='web', digests=files,
                                                    contract=contract('web'), graphs={'web': 'f'*64}))
        self.context = web.binding()
        stack.enter_context(patch.object(web.registry, 'get', side_effect=self.data.__getitem__))
        self.connection = stack.enter_context(patch.object(web.http.client, 'HTTPSConnection')).return_value
        self.response = self.connection.getresponse.return_value
        self.response.status = 200
        self.response.read.side_effect = lambda n: self.stream.read(n)
        self.calls = 0
        run = web.command

        def local(folder, *args, publish=False):
            if not publish:
                if args[0] == 'npm':
                    self.assertIn('--offline', args)
                    self.assertIn('--ignore-scripts', args)
                return run(folder, *args)
            self.assertEqual(args[0], 'node')
            self.assertEqual(args[1].name, 'web_put.cjs')
            self.assertEqual(args[2].name, 'npm-cli.js')
            self.assertEqual(args[4], web.digest(args[3]))
            self.calls += 1
            self.raw = args[3].read_bytes()
            self.stream = io.BytesIO(self.raw)
            self.entry = dict(name=web.WEB, version=self.version, buildNumber=123,
                              dist=dict(integrity=web.digest(args[3]),
                                        tarball=f'{web.URL}/{web.WEB}/-/axiom-{self.version}.tgz'))
            self.data[self.exact] = (200, self.entry)
            self.data[self.path][1].update({'dist-tags': {'latest': self.version}})
            self.data[self.path][1]['versions'][self.version] = self.entry
        stack.enter_context(patch.object(web, 'command', side_effect=local))

    def deliver(self, write):
        with tempfile.TemporaryDirectory() as tmp:
            web.deliver(self.context, self.archive, Path(tmp).resolve(), write=write)

    def test_only_readback_can_recover(self):
        download = web.download
        def interrupted(*args):
            if not args[2].exists() and fetch.call_count == 1:
                args[2].write_bytes(b'partial')
                raise ConnectionResetError()
            return download(*args)
        with patch.object(web, 'download', side_effect=interrupted) as fetch, patch.object(web.time, 'sleep'):
            self.deliver(True)
            self.assertEqual((fetch.call_count, self.calls), (2, 1))
            self.assertTrue(self.output.is_file())

    def test_native_only_plan_still_checks_web_and_both_first_creations(self):
        with patch.object(web.registry, 'release_plan', return_value={'mcp'}):
            web.preflight(self.context, False)
            with patch.dict(os.environ, FIRST_PUBLISH=''), self.assertRaises(ValueError):
                web.preflight(self.context, False)

    def test_single_publish_exact_install_and_read_only_reuse(self):
        self.deliver(True)
        proof = self.output.read_text().strip().removeprefix('proof=')
        self.assertRegex(proof, '^[a-f0-9]{64}$')
        self.stream = io.BytesIO(self.raw)
        with patch.dict(os.environ, GITHUB_JOB='publish', WEB_PROOF=proof):
            self.deliver(False)
            for drift in (dict(run='99'), dict(packet='43:'+'0'*64), dict(build='12')):
                with patch.dict(self.context, drift), self.assertRaises(ValueError):
                    self.deliver(False)
            with patch.dict(os.environ, WEB_PROOF=''), self.assertRaises(ValueError):
                self.deliver(False)
        with self.assertRaises(ValueError):
            web.preflight(self.context, False)
        self.assertEqual(self.calls, 1)
        self.assertEqual(self.connection.request.call_count, 2)

    def without_mcp(self, plan):
        with patch.object(web.local_delivery, 'release_plan', return_value=plan), \
                patch.object(web.registry, 'release_plan', return_value=plan):
            receipt = json.loads(os.environ['WEB_RECEIPT'])
            receipt['digests'].pop(web.local_delivery.MCP_ARCHIVE)
            os.environ.update(WEB_RECEIPT=json.dumps(receipt),
                              FIRST_PUBLISH=web.registry.PROTOCOL + '@' + self.version)
            self.context = web.binding()
            for path in list(self.data):
                if 'axiom-mcp' in path or (not plan and 'react-native' in path):
                    del self.data[path]
            self.deliver(True)
            proof = self.output.read_text().strip().removeprefix('proof=')
            self.stream = io.BytesIO(self.raw)
            with patch.dict(os.environ, GITHUB_JOB='publish', WEB_PROOF=proof):
                self.deliver(False)
            self.assertEqual(self.calls, 1)
            self.assertEqual(self.connection.request.call_count, 2)

    def test_two_packages_still_require_the_first_web_write_and_readback(self):
        self.without_mcp(set())

    def test_seven_packages_still_require_the_first_web_write_and_readback(self):
        self.without_mcp({'reactNative'})

    def test_no_waiver_for_other_packages_or_first_creation(self):
        for name, version in web.registry.coordinates().items():
            if name == web.WEB:
                continue
            path = '/' + name.replace('/', '%2f') + '/' + version
            with patch.dict(self.data, {path: (200, dict(name=name, version=version))}), self.assertRaises(ValueError):
                web.preflight(self.context, False)
        with patch.dict(os.environ, FIRST_PUBLISH=''), self.assertRaises(ValueError):
            web.preflight(self.context, False)
        with patch.dict(self.data, {'/-/whoami': (401, {})}), self.assertRaises(ValueError):
            web.preflight(self.context, False)
        self.assertEqual(self.calls, 0)

    def test_wrong_sha_tag_build_actor_or_job(self):
        for change in (dict(GITHUB_RUN_ATTEMPT='2'), dict(GITHUB_RUN_ID='4'), dict(GITHUB_SHA='b'*40),
                       dict(GITHUB_REF_PROTECTED='false'), dict(GITHUB_REF='refs/heads/main'),
                       dict(GITHUB_EVENT_NAME='pull_request'), dict(GITHUB_TRIGGERING_ACTOR='other'),
                       dict(GITHUB_RUN_NUMBER='88'), dict(WEB_PACKET=''), dict(RUNNER_ENVIRONMENT='self-hosted')):
            with patch.dict(os.environ, change), self.assertRaises(ValueError):
                web.binding()
        with patch.dict(os.environ, GITHUB_JOB='publish'), self.assertRaises(ValueError):
            self.deliver(True)
        self.assertEqual(self.calls, 0)

    def test_reject_failed_download_redirect_tamper_or_bad_metadata(self):
        self.response.status = 302
        with self.assertRaises(ValueError):
            self.deliver(True)
        self.assertFalse(self.output.exists())
        self.assertEqual(self.calls, 1)
        self.response.status = 200
        sri = self.entry['dist']['integrity']

        def verify():
            web.download(self.context, sri, self.root / 'bad', len(self.raw))
        for change in (dict(name='foreign'), dict(buildNumber=124), dict(version='2.10.1'),
                       dict(dist=dict(self.entry['dist'], tarball='https://other.invalid/a')),
                       dict(dist=dict(self.entry['dist'], integrity='other'))):
            with patch.dict(self.entry, change), self.assertRaises(ValueError):
                verify()
        with patch.dict(self.data[self.path][1]['dist-tags'], latest='2.3.0'), self.assertRaises(ValueError):
            verify()
        self.stream = io.BytesIO(b'!' + self.raw[1:])
        with self.assertRaisesRegex(ValueError, 'tarball changed'):
            verify()
        self.assertEqual(self.calls, 1)

    def test_interrupted_after_write_only_reads_same_packet(self):
        self.deliver(True)
        self.output.unlink()
        self.stream = io.BytesIO(self.raw)
        self.deliver(True)
        self.assertEqual(self.calls, 1)
        self.assertTrue(self.output.exists())
