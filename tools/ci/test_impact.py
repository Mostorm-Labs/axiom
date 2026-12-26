"""Exercise the planner on data-only commits, without running any fixture."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.ci import impact as api


class ImpactTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(temp.name)
        self.git("init", "-q")
        self.git("config", "user.name", "fixture")
        self.git("config", "user.email", "fixture@example.invalid")
        self.workflow = ".github/workflows/manual.yml"
        self.script = "tools/release/announce.py"
        self.shared = [api.TEST, api.FORMAL, api.SENDER, "tools/release/registry_receipt.py"]
        for p in self.shared + ["tools/ci/example", "docs/guide.md"]:
            self.write(p, "original")
        self.base = self.commit()
        self.write(self.workflow, "permissions: read-all\nrun: announce")
        self.write(self.script, "raise Exception('announce fixture must never execute')")
        self.write(api.TEST, "original\nimport announce")
        self.tip = self.commit()
        pair = [self.workflow, self.script]
        proof = api.fingerprint(self.base, self.shared) + ":" + api.fingerprint(self.tip, self.shared + pair)
        allow = Path(temp.name) / ".git"
        (allow / "notices.txt").write_text(proof + "\n")
        # Keep policy identity inputs outside the synthetic Git tree.
        (allow.parent / "version_scope.py").write_bytes((api.POLICY.parent / "version_scope.py").read_bytes())
        policy = patch.object(api, "POLICY", allow)
        policy.start()
        self.addCleanup(policy.stop)

    def git(self, *args):
        return subprocess.check_output(["git", *args], text=True).strip()

    def write(self, path, contents):
        Path(path).parent.mkdir(exist_ok=True, parents=True)
        Path(path).write_text(contents)

    def commit(self):
        self.git("add", "-A", "--", ".", ":(exclude)version_scope.py")
        self.git("commit", "-qm", "fixture")
        return self.git("rev-parse", "HEAD")

    def plan(self, base=None, tip=None, **options):
        base, tip = base or self.base, tip or self.tip
        merge = self.git("commit-tree", tip + "^{tree}", "-p", base, "-p", tip, "-m", "merge")
        return api.compare(base, tip, merge, **options)

    def test_reviewed_add_delete_and_shadow(self):
        self.assertEqual(self.plan()["selected"], ["ci", "release"])
        shadow = self.plan(mode="compare")
        self.assertEqual(shadow["selected"], shadow["baseline"])
        self.assertEqual(shadow["candidate"], ["ci", "release"])
        for path in (self.workflow, self.script):
            Path(path).unlink()
        self.write(api.TEST, "original")
        self.assertEqual(self.plan(self.tip, self.commit())["selected"], ["ci", "release"])

    def test_write_permission_or_extra_caller_rejected(self):
        self.write(".github/routing/other.py", "import announce")
        self.assertIsNone(self.plan(tip=self.commit())["notice"])
        Path(".github/routing/other.py").unlink()
        self.write(self.workflow, "permissions: write-all")
        self.assertIsNone(self.plan(tip=self.commit())["notice"])

    def test_script_and_test_tampering(self):
        self.write(self.script, "pass")
        self.assertIsNone(self.plan(tip=self.commit())["notice"])
        Path(api.TEST).unlink()
        self.assertIsNone(self.plan(tip=self.commit())["notice"])

    def test_mixed_union_policy_and_unknown(self):
        self.write("sdk/react-native/windows/AxiomModule.h", "binding")
        result = self.plan(tip=self.commit())
        self.assertEqual(set(result["selected"]), {"rn", "rnw", "windows", "ci", "release"})
        self.write("tools/ci/classify.py", "pass")
        result = self.plan(tip=self.commit())
        self.assertTrue(set(result["baseline"]) <= set(result["selected"]))
        self.write("mystery/run.py", "pass")
        self.assertEqual(set(self.plan(tip=self.commit())["selected"]), api.classify.LANES)

    def test_truncation_and_stale_merge(self):
        with self.assertRaises(ValueError):
            self.plan(count=2)
        with self.assertRaises(ValueError):
            api.compare(self.base, self.tip, self.tip)

    def test_document_and_move(self):
        self.write("docs/guide.md", "edited")
        tip = self.commit()
        self.assertEqual(self.plan(self.tip, tip)["selected"], ["docs"])
        Path("docs/guide.md").rename("docs/runner.py")
        moved = self.plan(tip, self.commit(), count=1)
        self.assertEqual(len(moved["reasons"]), 2)
        self.assertTrue(api.classify.CORE <= set(moved["selected"]))
        self.write("docs/api/canvas_runtime_api_v1.manifest.json", "{}")
        self.assertIn("ci", self.plan(tip, self.commit())["selected"])

    def test_fc08_and_darwin(self):
        self.write("tests/fc08/fixtures/input-overlay.json", "{}")
        self.assertIn("ci", self.plan(self.tip, self.commit())["selected"])
        self.write("demos/web/serve.py", "pass")
        self.assertIn("headless", self.plan(self.tip, self.commit())["selected"])

    def test_rollback_keeps_mandatory_checks(self):
        self.write("demos/web/serve.py", "pass")
        changed = self.commit()
        old = self.plan(tip=changed, mode="legacy")
        self.assertTrue({"headless", "windows", "web_server"} <= set(old["selected"]))
        with self.assertRaises(ValueError):
            self.plan(mode="invalid")

    def test_shared_release_edit_blocks_notice(self):
        self.write(api.FORMAL, "permissions: write-all")
        result = self.plan(tip=self.commit())
        self.assertIsNone(result["notice"])
        self.assertEqual(result["selected"], result["baseline"])
