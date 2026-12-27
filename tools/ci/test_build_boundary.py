"""The cache may avoid code generation, never either product graph or query."""
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from verification.native.platform.tests import check_build_boundary as boundary


class BoundaryTests(unittest.TestCase):
    def exercise(self, *, cached, leak="", omit=False):
        calls = []

        def command(args, *, cwd):
            if "-S" in args:
                label = "on" if "-DAXIOM_BUILD_VERIFICATION=ON" in args else "off"
                directory = Path(args[args.index("-B") + 1])
                self.assertFalse(list(directory.iterdir()))
                (directory / "label").write_text(label)
                self.assertEqual(any("-fcache-compile-job" in arg for arg in args), cached)
                calls.append(("configure", label))
            elif "--build" in args:
                self.assertEqual(args[-1], boundary.PRODUCTION_TARGET)
                calls.append(("build", (Path(args[2]) / "label").read_text()))
            else:
                label = (Path(args[2]) / "label").read_text()
                calls.append((args[4], label))
                if args[4] == "targets" and (label == "on" and not omit or leak == "off"):
                    return " ".join(boundary.VERIFICATION_TARGETS)
                if args[4] == "query" and leak == label + "-query":
                    return boundary.VERIFICATION_TARGETS[0]
            return ""

        with tempfile.TemporaryDirectory() as temp, patch.object(boundary, "run", command), \
                patch.object(boundary, "local_store", return_value=Path(temp) if cached else None):
            boundary.check(Path(temp), cmake="cmake", ninja="ninja", keep=None)
        return calls

    def test_cold_and_warm_both_build_distinct_graphs(self):
        for cached in (True, False):
            self.assertEqual(self.exercise(cached=cached),
                             [(step, graph) for graph in ("on", "off")
                              for step in ("configure", "targets", "build", "query")])
            for opts in [dict(omit=True), dict(leak="off"), dict(leak="on-query"), dict(leak="off-query")]:
                with self.assertRaises(boundary.BoundaryError):
                    self.exercise(cached=cached, **opts)

    def test_only_opt_in_darwin_pr_may_probe(self):
        from tools.ci import apple_build
        for event, opt, compiler, platform in (("push", "1", "", "darwin"), ("pull_request", "", "", "darwin"),
                                                ("pull_request", "1", "other", "darwin"),
                                                ("pull_request", "1", "", "linux")):
            with patch.dict(os.environ, dict(GITHUB_EVENT_NAME=event, AXIOM_PR_BOUNDARY_CACHE=opt,
                                              CXX=compiler)), patch.object(boundary.sys, "platform", platform), \
                    patch.object(apple_build, "fingerprint") as probe:
                self.assertIsNone(boundary.local_store(Path.cwd(), Path.cwd()))
                probe.assert_not_called()
