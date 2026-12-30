"""Exercise only the read-only Apple receipt invocation, never the publication shell."""
import ast
import inspect
import json
import os
import re
from pathlib import Path
import subprocess
import tempfile
import textwrap
import unittest
from unittest.mock import patch

from tools.ci import pr_mac

ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github/workflows"


def entry(workflow):
    marker = "          bash .github/routing/apple-adapter.sh\n          python - <<'PYTHON'\n"
    before, rest = workflow.split(marker)
    step = before.rsplit("      - name:", 1)[1]
    match = re.search(r"^        if: (.+)$", step, re.M)
    if "        id: adapter\n" not in step or not match:
        raise ValueError("Missing formal Apple adapter")
    expression = match.group(1)
    # Evaluate the real predicate without executing the release shell. Automatic
    # dispatch must match the tag and reviewed SHA; local validation remains.
    script = r"""
const expression=process.argv[1], sha='a'.repeat(40), startsWith=(x,y)=>x.startsWith(y)
const run=new Function('github','inputs','startsWith','return !!('+expression+')')
const base={event_name:'workflow_dispatch',ref:'refs/tags/v3.0.0',sha,event:{inputs:{publish_release:'true',reviewed_sha:sha}}}
const local={role:'apple',lane:'local'}
if (!run({...base,event_name:'push'},{},startsWith) || !run(base,{},startsWith) ||
    run({...base,ref:'refs/heads/feature'},{},startsWith) ||
    run({...base,event:{inputs:{publish_release:'true',reviewed_sha:'b'.repeat(40)}}},{},startsWith) ||
    !run({...base,ref:'refs/heads/main'},local,startsWith) ||
    run({...base,event_name:'pull_request',ref:'refs/heads/main'},{},startsWith)) process.exit(1)
"""
    if subprocess.run(['node', '-e', script, expression], capture_output=True).returncode:
        raise ValueError("Invalid formal Apple adapter condition")
    body, _ = rest.split("\n          PYTHON\n      - id: adapter_upload", 1)
    code = textwrap.dedent(body)
    statements = ast.parse(code).body
    call = statements[-1].value
    if not isinstance(call, ast.Call) or ast.unparse(call.func) != "verify_files":
        raise ValueError("Disconnected Apple verifier")
    bound = inspect.signature(pr_mac.verify_files).bind(*call.args)
    # Limit execution to the read-only block. No other command or expression
    # from the release workflow belongs in this fixture.
    setup = ast.parse("""
import os, subprocess
from pathlib import Path
from tools.ci.pr_mac import verify_files
tree = subprocess.check_output(["git", "rev-parse", "HEAD^{tree}"], text=True).strip()
""")
    if (ast.dump(ast.Module(body=statements[:-1], type_ignores=[])) != ast.dump(setup)
            or not isinstance(statements[-1], ast.Expr) or call.keywords
            or [ast.unparse(v) for v in bound.arguments.values()] != [
                "Path('out')", "Path('verification/evidence/g0/gt-g0-13')", "{'adapter'}", "os.environ", "tree"]):
        raise ValueError("Unexpected release verifier invocation")
    return code


class ReleaseEntry(unittest.TestCase):
    def test_preflight_precedes_heavy_builds(self):
        for name, prerequisite, jobs in (
                ("main-regression", "admit", ("route_mac", "conformance", "semantic", "infrastructure")),
                ("pr-gate", "classify", ("core", "semantic", "android", "windows_adapter", "sdk"))):
            workflow = (WORKFLOWS / (name + ".yml")).read_text()
            blocks = re.split(r"^  ([\w-]+):$", workflow.split("\njobs:\n")[1], flags=re.M)
            graph = dict(zip(blocks[1::2], blocks[2::2]))
            self.assertIn("      - run: python3 -m unittest tools.ci.test_release_entry\n", graph[prerequisite])
            self.assertNotIn("continue-on-error:", graph[prerequisite])
            for job in jobs:
                self.assertRegex(graph[job], r"needs: \[?" + prerequisite + r"\b")

    def test_real_checkout_and_receipt(self):
        workflow = (WORKFLOWS / "rn-execute.yml").read_text()
        code = entry(workflow)
        with self.assertRaises(TypeError):
            entry(workflow.replace("os.environ, tree)", "os.environ)"))
        with self.assertRaises(ValueError):
            entry(workflow.replace("verify_files(Path", "unused(Path"))
        sha = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
        tree = subprocess.check_output(["git", "rev-parse", "HEAD^{tree}"], text=True).strip()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            adapter = root / "verification/evidence/g0/gt-g0-13"
            targets = ["ios", "ipados"]
            for target in targets:
                (adapter / target).mkdir(parents=True)
                (adapter / target / "summary.json").write_text(json.dumps(dict(
                    sourceCommit=sha, physicalExecution=False, executionKind="logical-reference",
                    applicableCount=1)))
            manifest = dict(format="axiom-platform-apple-evidence-manifest-v1", sourceCommit=sha,
                            targets=targets, files=[dict(path=p, sha256=h)
                                                   for p, h in pr_mac.files(adapter).items()])
            env = dict(PATH=os.environ["PATH"], GITHUB_SHA=sha)
            env["GIT_DIR"] = subprocess.check_output(
                ["git", "rev-parse", "--absolute-git-dir"], text=True).strip()
            with patch.dict(os.environ, env, clear=True), patch.object(
                    pr_mac, "verify_files", wraps=pr_mac.verify_files) as verify:
                cwd = Path.cwd()
                try:
                    os.chdir(root)
                    (adapter / "manifest.json").write_text(json.dumps(manifest))
                    exec(code, {})
                    verify.assert_called_once_with(Path("out"), adapter.relative_to(root),
                                                   {"adapter"}, os.environ, tree)
                    with self.assertRaises((TypeError, AttributeError)):
                        exec(code.replace("os.environ, tree)", "tree, os.environ)"), {})
                    manifest["sourceCommit"] = "0" * 40
                    (adapter / "manifest.json").write_text(json.dumps(manifest))
                    with self.assertRaisesRegex(ValueError, "Wrong Apple adapter"):
                        exec(code, {})
                finally:
                    os.chdir(cwd)
