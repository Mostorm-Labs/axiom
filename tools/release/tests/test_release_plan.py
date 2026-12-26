"""Signed scope, offline registry simulation and exact packet membership."""
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch

from tools.release import local_delivery, registry_preflight as registry, registry_receipt, web_first
from tools.release.tests import test_registry_preflight


class Scope(TestCase):
    def test_only_reviewed_legacy_plans_inherit_mcp(self):
        with TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "sdk").mkdir()
            for version in ("2.10.5", "2.10.6", "2.10.7"):
                (root / "sdk/version.json").write_text(json.dumps(dict(version=version)))
                for plan in ({}, dict(reactNative=version), dict(reactNative=version, unsignedWindows=version),
                             dict(mcp=version), dict(mcp="1.0.0")):
                    (root / "sdk/release-plan.json").write_text(json.dumps(plan))
                    expected = {k for k, v in plan.items() if v == version}
                    if version != "2.10.7" and "unsignedWindows" in expected:
                        expected.add("mcp")
                    self.assertEqual(registry.release_plan(root), expected)

    def test_optional_coordinates_never_enter_reads_receipts_or_packets(self):
        fixture = test_registry_preflight.RegistryTests()
        fixture.setUp()
        for rn, mcp, count in [(False, False, 2), (True, False, 7), (False, True, 3), (True, True, 8)]:
            plan = ({"reactNative"} if rn else set()) | ({"mcp"} if mcp else set())
            with self.subTest(rn=rn, mcp=mcp), patch.object(registry, "release_plan", return_value=plan), \
                    patch.object(registry_receipt.registry, "release_plan", return_value=plan), \
                    patch.object(local_delivery, "release_plan", return_value=plan), \
                    patch.dict(os.environ, GITHUB_EVENT_NAME="push", clear=True):
                packages = registry.coordinates()
                self.assertEqual(len(packages), count)
                first = ",".join(sorted(registry.first_coordinates(packages)))
                os.environ["FIRST_PUBLISH"] = first
                context = dict(version=packages[registry.WEB])
                with patch.object(registry, "get", side_effect=fixture.responses.__getitem__) as get:
                    web_first.preflight(context, False)
                    reads = [c.args[0] for c in get.call_args_list]
                    self.assertEqual(any("axiom-mcp" in r for r in reads), mcp)
                    self.assertEqual(any("react-native" in r for r in reads), rn)
                doc = json.loads(registry_receipt.payload("a"*40, "t", "b"*40, 42, "user", "age1"+"a"*58, first, 1))
                self.assertEqual(doc["packages"], packages)
                roles = local_delivery.delivery_roles()
                self.assertEqual("winrn" in roles, rn)
                self.assertEqual(local_delivery.MCP_ARCHIVE in roles["web"], mcp)
                if not mcp:
                    with self.assertRaises(ValueError):
                        registry.check(packages, fixture.first, fixture.responses.__getitem__)
                    with self.assertRaises(ValueError):
                        registry_receipt.payload("a"*40, "t", "b"*40, 42, "user", "age1"+"a"*58, fixture.first, 1)
