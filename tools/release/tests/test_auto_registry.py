import copy
import hashlib
from pathlib import Path
import tempfile
import unittest

from tools.release import auto_registry, registry_preflight
from tools.release.tests.test_release_recovery_e2e import InMemoryGitHub


class AutoRegistryTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.world = InMemoryGitHub(root)
        self.candidates = {}
        for name in (registry_preflight.WEB, registry_preflight.PROTOCOL, registry_preflight.MCP):
            path = root / (name.split('/')[-1] + '.tgz')
            path.write_bytes(name.encode())
            self.candidates[name] = {'path':path, 'version':self.world.identity['version'],
                                     'sha256':hashlib.sha256(path.read_bytes()).hexdigest()}
        self.uploaded = {}
        self.events = []

    def validate(self, name, path, version, identity):
        self.events.append(('validate', name))
        self.assertEqual(version, identity['version'])

    def publish(self, path, version, tag, *, name, allow_first, recovery_tag, allow_newer_latest):
        self.assertFalse(allow_first)
        self.assertTrue(allow_newer_latest)
        self.assertEqual(recovery_tag, 'axiom-recovery-42-1')
        self.events.append(('publish', name))
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        if name in self.uploaded and self.uploaded[name] != digest:
            raise ValueError('different registry content')
        result = 'already-published-identical' if name in self.uploaded else 'published-and-verified'
        self.uploaded[name] = digest
        return result

    def readback(self, name, version, integrity, *, build):
        self.events.append(('readback', name))
        self.assertTrue(integrity.startswith('sha512-'))
        self.assertEqual(build, None if name == registry_preflight.MCP else self.world.identity['build'])
        if self.uploaded.get(name) != self.candidates[name]['sha256']:
            raise ValueError('Different published archive')

    def preflight(self, packages):
        return {name + '@' + version: 'occupied' if name in self.uploaded else 'available'
                for name, version in packages.items()}

    def run_delivery(self, **overrides):
        args = dict(identity=self.world.identity, facts=self.world.facts, candidates=self.candidates,
                    include_mcp=True, validate=self.validate, publish=self.publish, readback=self.readback,
                    preflight=self.preflight)
        return auto_registry.deliver(**(args | overrides))

    def test_all_candidates_checked_before_write_and_identical_retry(self):
        self.run_delivery()
        self.assertEqual([kind for kind, _ in self.events[:3]], ['validate'] * 3)
        self.events.clear()
        self.assertEqual(set(self.run_delivery().values()), {'already-published-identical'})

    def test_partial_registry_failure_then_same_batch_resume(self):
        def fail_on_protocol(path, version, tag, *, name, allow_first, recovery_tag, allow_newer_latest):
            if name == registry_preflight.PROTOCOL:
                raise RuntimeError('synthetic registry failure')
            return self.publish(path, version, tag, name=name, allow_first=allow_first,
                                recovery_tag=recovery_tag, allow_newer_latest=allow_newer_latest)
        with self.assertRaises(RuntimeError):
            self.run_delivery(publish=fail_on_protocol)
        self.assertEqual(set(self.uploaded), {registry_preflight.WEB})
        result = self.run_delivery()
        self.assertEqual(result[registry_preflight.WEB], 'already-published-identical')
        self.assertEqual(set(result), set(self.candidates))

    def test_first_selected_initialized_package_uses_current_batch(self):
        namespace = registry_preflight.PROTOCOL
        def scope(packages):
            return {name+'@'+version:('empty initialized' if name == namespace else 'available')
                    for name,version in packages.items()}
        def publish(path, version, tag, *, name, allow_first, recovery_tag, allow_newer_latest, allow_empty=False):
            self.assertEqual(allow_empty,name == namespace)
            return self.publish(path,version,tag,name=name,allow_first=allow_first,
                                recovery_tag=recovery_tag,allow_newer_latest=allow_newer_latest)
        result=self.run_delivery(preflight=scope,publish=publish)
        self.assertEqual(set(result),set(self.candidates))
        self.events.clear()
        candidates={name:item for name,item in self.candidates.items() if name != registry_preflight.MCP}
        self.run_delivery(candidates=candidates,include_mcp=False,preflight=scope,publish=publish)
        self.assertNotIn(('publish',registry_preflight.MCP),self.events)
        def bad(packages): return {name+'@'+version:('empty initialized' if name == registry_preflight.WEB else 'available') for name,version in packages.items()}
        with self.assertRaises(ValueError): self.run_delivery(preflight=bad,publish=publish)

    def test_first_mcp_namespace_is_scoped_to_the_selected_package(self):
        def scope(packages):
            return {name+'@'+version:('empty initialized' if name == registry_preflight.MCP else 'available')
                    for name,version in packages.items()}
        def publish(path, version, tag, *, name, allow_first, recovery_tag, allow_newer_latest, allow_empty=False):
            self.assertEqual(allow_empty,name == registry_preflight.MCP)
            return self.publish(path,version,tag,name=name,allow_first=allow_first,
                                recovery_tag=recovery_tag,allow_newer_latest=allow_newer_latest)
        result=self.run_delivery(preflight=scope,publish=publish)
        self.assertEqual(result[registry_preflight.MCP],'published-and-verified')

    def test_existing_different_bytes_stop_without_overwrite(self):
        self.uploaded[registry_preflight.WEB] = '0' * 64
        with self.assertRaises(ValueError):
            self.run_delivery()
        self.assertEqual(self.uploaded, {registry_preflight.WEB:'0' * 64})

    def test_unknown_registry_state_stops_before_any_write(self):
        def unknown(packages):
            return {name + '@' + version: 'unknown' for name, version in packages.items()}
        with self.assertRaises(ValueError):
            self.run_delivery(preflight=unknown)
        self.assertEqual(self.uploaded, {})

    def test_cancelled_cross_round_or_tampered_candidate_never_writes(self):
        facts = copy.deepcopy(self.world.facts)
        facts['regression']['result'] = 'cancelled'
        with self.assertRaises(ValueError):
            self.run_delivery(facts=facts)
        facts = copy.deepcopy(self.world.facts)
        facts['g0']['run'] += 1
        with self.assertRaises(ValueError):
            self.run_delivery(facts=facts)
        self.candidates[registry_preflight.MCP]['path'].write_bytes(b'tampered')
        with self.assertRaises(ValueError):
            self.run_delivery()
        self.assertEqual(self.uploaded, {})
