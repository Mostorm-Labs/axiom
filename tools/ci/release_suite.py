"""Validate discovery before sharing the PR release suite with the CI lane."""
from pathlib import Path
import unittest

OVERLAP = ("test_mac_policy", "test_sdk_queue", "test_sdk_routing",
           "test_stage_locked_assets", "test_locked_build_tools", "test_version_identity",
           "test_npm_publish", "test_mcp_package", "test_registry_preflight", "test_release_plan")


def cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from cases(test)
        else:
            yield test


def discover():
    root = Path(__file__).resolve().parents[2]
    loader = unittest.TestLoader()
    suite = loader.discover(str(root / "tools/release/tests"))
    tests = list(cases(suite))
    modules = {test.__class__.__module__ for test in tests}
    if loader.errors or not set(OVERLAP) <= modules or len({t.id() for t in tests}) != len(tests):
        raise ValueError("Incomplete or duplicate release discovery: " + str(loader.errors))
    return suite


if __name__ == "__main__":
    result = unittest.TextTestRunner(verbosity=2).run(discover())
    if not result.wasSuccessful() or result.testsRun <= len(result.skipped):
        raise SystemExit(1)
