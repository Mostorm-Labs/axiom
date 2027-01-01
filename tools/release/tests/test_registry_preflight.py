"""Offline, synthetic responses only. Never read npm configuration."""
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import os
import unittest
from unittest.mock import patch

from tools.release import registry_preflight as registry


class RegistryTests(unittest.TestCase):
    def setUp(self):
        # Exercise the full three-coordinate fixture even on native-only revisions.
        with patch.object(registry, 'release_plan', return_value={'mcp'}):
            self.packages = registry.coordinates()
        self.assertEqual(len(self.packages), 3)
        self.first = ','.join(name + '@' + self.packages[name] for name in (registry.PROTOCOL, registry.MCP))
        self.responses = {
            '/-/whoami': (200, {'username': 'reader'}),
            '/@mostorm%2faxiom/2.3.0': (200, {'name': registry.WEB, 'version': '2.3.0'}),
        }
        for name, version in self.packages.items():
            path = '/' + name.replace('/', '%2f')
            if name in (registry.PROTOCOL, registry.MCP):
                self.responses[path] = self.responses[path + '/' + version] = (404, {'error': 'no such package available'})
            else:
                self.responses[path] = (200, {'name': name, 'versions': {'2.3.0': {}}})
                self.responses[path + '/' + version] = (404, {'error': f"this version doesn't exist: {version}"})

    def check(self):
        return registry.check(self.packages, self.first, self.responses.__getitem__)

    def test_reused_publisher_token_is_used_only_for_fixed_host_get(self):
        calls = []
        class Response:
            status = 200
            def read(self, limit):
                return b'{}'
        class Connection:
            def __init__(self, host, timeout):
                calls.append(('connect', host, timeout))
            def request(self, method, path, headers):
                calls.append(('request', method, path, headers.get('Authorization')))
            def getresponse(self):
                return Response()
            def close(self):
                calls.append(('close',))
        with patch.dict(os.environ, {'NODE_AUTH_TOKEN':'synthetic'}, clear=True), \
             patch.object(registry.http.client, 'HTTPSConnection', Connection):
            self.assertEqual(registry.get('/-/whoami'), (200, {}))
        self.assertEqual(calls, [('connect', 'npm.nearhub.cc', 15),
                                 ('request', 'GET', '/-/whoami', 'Bearer synthetic'), ('close',)])
        with patch.dict(os.environ, {'NODE_AUTH_TOKEN':''}, clear=True), \
             patch.object(registry.http.client, 'HTTPSConnection', side_effect=AssertionError('must not connect')):
            with self.assertRaises(ValueError):
                registry.get('/-/whoami')

    def test_automatic_scope_uses_visible_package_not_fixed_version(self):
        path = '/@mostorm%2faxiom'
        self.responses[path] = (200, {'name': registry.WEB, 'versions': {'4.5.6': {}}})
        self.responses[path + '/4.5.6'] = (200, {'name': registry.WEB, 'version': '4.5.6'})
        del self.responses[path + '/2.3.0']
        result = registry.check_auto(self.packages, '', self.responses.__getitem__)
        self.assertEqual(result[registry.WEB + '@' + self.packages[registry.WEB]], 'available')
        self.assertEqual(result[registry.PROTOCOL + '@' + self.packages[registry.PROTOCOL]], 'unknown')
        with self.assertRaises(ValueError):
            registry.check_auto(self.packages, self.first, self.responses.__getitem__)

    def test_new_tag_checks_cannot_publish_behind_a_newer_stable_package(self):
        path = '/@mostorm%2faxiom'
        package = self.responses[path][1]
        package['dist-tags'] = {'latest': '2.3.0'}
        version = self.packages[registry.WEB]
        def read():
            return registry.check_auto({registry.WEB:version}, read=self.responses.__getitem__, newest=True)
        self.assertEqual(read(), {registry.WEB+'@'+version:'available'})
        package['versions']['99.0.0'] = {}
        self.responses[path+'/99.0.0'] = (200, dict(name=registry.WEB, version='99.0.0'))
        self.assertNotEqual(read(), {registry.WEB+'@'+version:'available'})

    def test_unselected_mcp_is_never_queried(self):
        packages = {name:version for name,version in self.packages.items() if name != registry.MCP}
        seen = []
        def read(path):
            seen.append(path)
            if 'axiom-mcp' in path: raise AssertionError('unselected package queried')
            return self.responses[path]
        result = registry.check_auto(packages, '', read)
        self.assertEqual(set(result), {name+'@'+version for name,version in packages.items()})
        self.assertFalse(any('axiom-mcp' in path for path in seen))
        self.assertEqual(result[registry.PROTOCOL+'@'+packages[registry.PROTOCOL]], 'unknown')

    def test_administrator_initialized_empty_namespaces_need_current_visible_metadata(self):
        for name in (registry.PROTOCOL, registry.MCP):
            path = '/'+name.replace('/','%2f')
            version = self.packages[name]
            self.responses[path] = (200, {'name':name,'versions':{},'dist-tags':{}})
            self.responses[path+'/'+version] = (404, {'error':f"this version doesn't exist: {version}"})
            packages = {registry.WEB:self.packages[registry.WEB],name:version}
            spec = name+'@'+version
            self.assertEqual(registry.check_auto(packages,read=self.responses.__getitem__,namespaces='')[spec],'unknown')
            self.assertEqual(registry.check_auto(packages,read=self.responses.__getitem__,namespaces=name)[spec],'empty initialized')
            self.responses[path] = (200, {'name':name,'versions':{}})
            self.assertEqual(registry.check_auto(packages,read=self.responses.__getitem__,namespaces=name)[spec],'unknown')
            self.responses[path] = (404, {'error':'no such package'})
            self.assertEqual(registry.check_auto(packages,read=self.responses.__getitem__,namespaces=name)[spec],'unknown')
            self.responses[path] = (200, {'name':name,'versions':{},'dist-tags':{'latest':'1.0.0'}})
            self.assertEqual(registry.check_auto(packages,read=self.responses.__getitem__,namespaces=name)[spec],'unknown')
        for invalid in (registry.WEB,registry.PROTOCOL+','+registry.PROTOCOL,'*'):
            with self.assertRaises(ValueError): registry.check_auto(self.packages,read=self.responses.__getitem__,namespaces=invalid)

    def test_namespace_attestation_must_be_read_from_exact_protected_environment(self):
        value=registry.PROTOCOL+','+registry.MCP
        path='environments/axiom-release-preflight/variables/AXIOM_EMPTY_NAMESPACES'
        calls=[]
        def read(request):
            calls.append(request)
            return {'name':'AXIOM_EMPTY_NAMESPACES','value':value}
        self.assertEqual(registry.verify_namespaces(read,'axiom-release-preflight',value),{registry.PROTOCOL,registry.MCP})
        self.assertEqual(calls,[path])
        self.assertEqual(registry.verify_namespaces(lambda _:self.fail('unexpected API'),'axiom-release-preflight',''),set())
        with self.assertRaises(ValueError): registry.verify_namespaces(lambda _: {'name':'AXIOM_EMPTY_NAMESPACES','value':registry.PROTOCOL},'axiom-release-preflight',value)
        with self.assertRaises(ValueError): registry.verify_namespaces(read,'untrusted',value)

    def test_automatic_scope_requires_authentication_and_exact_visible_sample(self):
        for path, response in [('/-/whoami', (403, {})),
                               ('/@mostorm%2faxiom', (404, {'error': 'hidden'})),
                               ('/@mostorm%2faxiom', (200, {'name': registry.WEB, 'versions': {'bad': {}}})),
                               ('/@mostorm%2faxiom/2.3.0', (200, {'name': registry.MCP, 'version': '2.3.0'}))]:
            with self.subTest(path=path), patch.dict(self.responses, {path: response}), self.assertRaises(ValueError):
                registry.check_auto(self.packages, '', self.responses.__getitem__)

    def test_expiring_rn_selection(self):
        from pathlib import Path
        from tempfile import TemporaryDirectory
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'sdk').mkdir()
            (root / 'sdk/version.json').write_text('{"version":"9.0.1"}')
            plan = root / 'sdk/release-plan.json'
            plan.write_text('{"unsignedWindows":"9.0.0"}')
            self.assertEqual(registry.release_plan(root), set())
            for bad in ('{"reactNative":"9.0.0"}', '{"reactNative":"*"}', '{"reactNative":true}', '{"unknown":"9.0.1"}'):
                plan.write_text(bad)
                with self.assertRaises(ValueError):
                    registry.release_plan(root)
        with patch.object(registry, 'release_plan', return_value={'mcp'}):
            packages = registry.coordinates()
            self.assertEqual(set(packages), {registry.WEB, registry.MCP, registry.PROTOCOL})
            self.assertEqual(len(registry.check(packages, self.first, self.responses.__getitem__)), 3)

    def test_first_creation_is_explicit_per_coordinate(self):
        result = self.check()
        self.assertEqual(list(result.values()).count('available'), 1)
        for spec in self.first.split(','):
            self.assertEqual(result[spec], 'first creation')
            self.assertEqual(registry.check(self.packages, '', self.responses.__getitem__)[spec], 'unknown')
        for invalid in (self.first + ',' + self.first, registry.WEB + '@' + self.packages[registry.WEB],
                        registry.MCP + '@0.0.0-invalid', '@other/pkg@0.1.0', 'none'):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                registry.check(self.packages, invalid, self.responses.__getitem__)

    def test_absence_requires_the_exact_authenticated_package_and_version(self):
        name = registry.WEB
        version = self.packages[name]
        spec = name + '@' + version
        path = '/' + name.replace('/', '%2f')
        endpoint = path + '/' + version
        missing = f"this version doesn't exist: {version}"
        for response in [(404, {'error': msg}) for msg in (
                'version not found', 'not found', 'no such package available', missing + '0',
                missing + '\\n', "this version doesn't exist: 999.0.0")] + [
                    (403, {'error': missing}), (302, {'error': missing}),
                    (404, {'error': missing, 'name': registry.WEB}),
                    (404, {'error': missing, 'version': version}),
                    (200, {'name': registry.MCP, 'version': version})]:
            with self.subTest(response=response), patch.dict(self.responses, {endpoint: response}):
                self.assertEqual(self.check()[spec], 'unknown')
        for changes in (dict(name=registry.MCP), dict(versions={}), dict(versions=None)):
            with patch.dict(self.responses[path][1], changes):
                self.assertEqual(self.check()[spec], 'unknown')
        with patch.dict(self.responses[path][1], {'dist-tags': {'latest': version}}):
            self.assertEqual(self.check()[spec], 'occupied')
        with patch.dict(self.responses['/@mostorm%2faxiom/2.3.0'][1], name=registry.MCP), self.assertRaises(ValueError):
            self.check()
        with patch.dict(self.responses['/-/whoami'][1], username=''), self.assertRaises(ValueError):
            self.check()

    def test_disagreement_or_occupied_is_never_free(self):
        for name, version in self.packages.items():
            path = '/' + name.replace('/', '%2f')
            spec = name + '@' + version
            with self.subTest(name=name), patch.dict(self.responses):
                self.responses[path + '/' + version] = (200, dict(name=name, version=version))
                self.assertEqual(self.check()[spec], 'occupied')
                self.responses[path + '/' + version] = (404, {'error': f"this version doesn't exist: {version}"})
                self.responses[path] = (200, dict(name=name, versions={'2.3.0': {}, version: {}}))
                self.assertEqual(self.check()[spec], 'occupied')
                self.responses[path] = (404, {'error': 'not found'})
                self.assertEqual(self.check()[spec], 'unknown')

    def test_untrusted_absence_denial_and_missing_scope(self):
        for path in ('/-/whoami', '/@mostorm%2faxiom/2.3.0'):
            for code in (200, 401, 403, 404):
                with patch.dict(self.responses, {path: (code, {})}), self.assertRaises(ValueError):
                    self.check()
        for name in (registry.PROTOCOL, registry.WEB):
            path = '/' + name.replace('/', '%2f')
            version = self.packages[name]
            for url in (path, path + '/' + version):
                for code in (200, 401, 403, 404, 500):
                    with patch.dict(self.responses, {url: (code, {'error': 'unauthorized'})}):
                        self.assertEqual(self.check()[name + '@' + version], 'unknown')
        key = '/@mostorm%2faxiom'
        with patch.dict(self.responses, {key: (404, dict(error='no such package')),
                                        key + '/' + self.packages[registry.WEB]: (404, dict(error='no such package'))}):
            self.assertEqual(self.check()[registry.WEB + '@' + self.packages[registry.WEB]], 'unknown')

    def test_https_get_only_without_redirects_or_diagnostics_containing_credentials(self):
        with patch.dict(os.environ, {'NODE_AUTH_TOKEN': 'synthetic-only'}, clear=True), \
                patch.object(registry.http.client, 'HTTPSConnection') as https:
            conn = https.return_value
            for status in (301, 302, 401, 403, 503):
                conn.getresponse.return_value.status = status
                with self.assertRaises(ValueError):
                    registry.get('/-/whoami')
                https.assert_called_with('npm.nearhub.cc', timeout=15)
                self.assertEqual(conn.request.call_args.args, ('GET', '/-/whoami'))
                self.assertIn('Authorization', conn.request.call_args.kwargs['headers'])
            conn.request.side_effect = OSError('synthetic-only')
            output = StringIO()
            with redirect_stdout(output), redirect_stderr(output):
                self.assertEqual(registry.main(), 1)
            self.assertNotIn('synthetic-only', output.getvalue())
            del os.environ['NODE_AUTH_TOKEN']
            with self.assertRaises(ValueError):
                registry.get('/-/whoami')
