#!/usr/bin/env python3
"""Regression checks that contract discovery fails when registrations disappear."""
import importlib.util
import json
from pathlib import Path
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
spec = importlib.util.spec_from_file_location('contract_vectors', HERE / 'test_contract.py')
vectors = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vectors)

class LiveDiscovery(unittest.TestCase):
    def setUp(self):
        self.source = (ROOT / 'packages/axiom-mcp/src/live-stdio.ts').read_text()
        self.generated = json.loads((ROOT / 'tools/command-contract/generated/mcp-tools.json').read_text())

    def test_real_source_matches_entire_contract(self):
        vectors.verify_live_registrations(self.source, self.generated)

    def test_removing_each_loop_entry_is_detected(self):
        _, methods = vectors.live_registrations(self.source)
        self.assertGreater(len(methods), 0)
        for name, method in methods.items():
            entry = "['" + name + "','" + method + "']"
            self.assertEqual(self.source.count(entry), 1)
            altered = self.source.replace(entry + ',', '', 1) if entry + ',' in self.source else self.source.replace(',' + entry, '', 1)
            with self.subTest(name=name), self.assertRaises(AssertionError):
                vectors.verify_live_registrations(altered, self.generated)

    def test_removing_loop_registration_is_detected(self):
        source = self.source.replace('server.registerTool(name,{description:commandDescriptions[name]',
                                     'server.notRegisterTool(name,{description:commandDescriptions[name]', 1)
        self.assertNotEqual(source, self.source)
        with self.assertRaises(AssertionError):
            vectors.verify_live_registrations(source, self.generated)

    def test_loop_method_mismatch_is_detected(self):
        _, methods = vectors.live_registrations(self.source)
        name, method = next(iter(methods.items()))
        entry = "['" + name + "','" + method + "']"
        with self.assertRaises(AssertionError):
            vectors.verify_live_registrations(self.source.replace(entry, "['" + name + "','wrong.method']", 1), self.generated)

if __name__ == '__main__':
    unittest.main()
