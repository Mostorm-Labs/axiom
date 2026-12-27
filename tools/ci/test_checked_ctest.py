import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.ci import checked_ctest as checks


class CheckedSuite(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.out = self.root / "output"
        env = patch.dict(os.environ, {"GITHUB_OUTPUT": str(self.out)}, clear=True)
        env.start()
        self.addCleanup(env.stop)

    def report(self, names, status="run"):
        path = self.root / "checked.xml"
        path.write_text("<testsuite>" + "".join(
            f'<testcase name="{n}" status="{status}"/>' for n in names) + "</testsuite>")
        return path

    def test_empty_missing_duplicate_and_skipped(self):
        for names, status in [([], "run"), (["a"], "run"), (["a", "a"], "run"),
                              (["a", "b"], "notrun")]:
            with self.assertRaises(ValueError):
                checks.verify({"a", "b"}, self.report(names, status))
        for role, names in (("platform", []), ("producer", checks.PLATFORM - {checks.BOUNDARY}),
                            ("semantic", checks.SEMANTIC)):
            with patch.object(checks, "output", return_value=json.dumps(
                    {"tests": [{"name": n} for n in names]})), self.assertRaises(ValueError):
                checks.run(self.root, role)
        self.assertFalse(self.out.exists())

    def test_only_matching_success_reuses_boundary(self):
        inventory = json.dumps({"tests": [{"name": n} for n in checks.PLATFORM]})
        with patch.object(checks, "output", return_value=inventory), patch.object(
                checks, "fingerprint", return_value="current"), patch.object(subprocess, "run") as run:
            run.side_effect = subprocess.CalledProcessError(1, "ctest")
            with self.assertRaises(subprocess.CalledProcessError):
                checks.run(self.root, "producer")
            self.assertFalse(self.out.exists())
            run.side_effect = lambda *a, **kw: self.report(checks.PLATFORM)
            checks.run(self.root, "producer")
            self.assertEqual(self.out.read_text(), "boundary=current\n")
            for proof in ("", "expired", "wrong-toolchain"):
                os.environ["BOUNDARY_PROOF"] = proof
                checks.run(self.root, "consumer")
                self.assertNotIn("-E", run.call_args.args[0])
            os.environ["BOUNDARY_PROOF"] = "current"
            run.side_effect = lambda *a, **kw: self.report(checks.PLATFORM - {checks.BOUNDARY})
            checks.run(self.root, "consumer")
            self.assertEqual(run.call_args.args[0][-2:], ["-E", "^" + checks.BOUNDARY + "$"])
            run.side_effect = lambda *a, **kw: self.report(checks.PLATFORM)
            checks.run(self.root, "platform")
            self.assertNotIn("-E", run.call_args.args[0])

    def test_proof_binds_image_tools_config_tree_and_attempt(self):
        tool = self.root / "compiler"
        tool.write_text("first")
        cache = self.root / "CMakeCache.txt"
        cache.write_text("".join(f"CMAKE_{key}:FILEPATH={tool}\n"
                                 for key in ("C_COMPILER", "CXX_COMPILER", "MAKE_PROGRAM")))
        os.environ.update(GITHUB_RUN_ID="1", GITHUB_RUN_ATTEMPT="1", GITHUB_SHA="a",
                          ImageOS="win", ImageVersion="v1", RUNNER_ARCH="X64")
        tree = "tree"
        def read(*args):
            if args[-1] == "HEAD^{tree}":
                return tree
            return "a" if args[-1] == "HEAD" else ""
        with patch.object(checks, "output", side_effect=read):
            original = checks.fingerprint(self.root)
            self.assertTrue(original)
            for key in ("GITHUB_RUN_ID", "GITHUB_RUN_ATTEMPT", "ImageVersion", "CL"):
                with patch.dict(os.environ, {key: "other"}):
                    self.assertNotEqual(original, checks.fingerprint(self.root))
            tree = "different"
            self.assertNotEqual(original, checks.fingerprint(self.root))
            tree = "tree"
            tool.write_text("changed")
            self.assertNotEqual(original, checks.fingerprint(self.root))
            tool.write_text("first")
            cache.write_text(cache.read_text() + "CMAKE_C_FLAGS:STRING=-O3\n")
            self.assertNotEqual(original, checks.fingerprint(self.root))
