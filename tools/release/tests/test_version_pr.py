import base64
import json
from pathlib import Path
import unittest
from unittest.mock import patch

from tools.ci.classify import classify
from tools.release import trusted_pin as pin, version_pr as gate


class VersionPR(unittest.TestCase):
    def setUp(self):
        self.version = json.loads(Path("sdk/version.json").read_text())["version"]
        self.head, self.base, self.merge, self.main = ("a"*40, "b"*40, "c"*40, "d"*40)
        repo = dict(id=gate.RID)
        self.pr = dict(number=18, title="Axiom SDK v" + self.version, draft=False,
                       head=dict(ref="release/v" + self.version, repo=repo, sha=self.head),
                       base=dict(ref="main", sha=self.base, repo=repo), user=dict(id=4),
                       merged=True, merge_commit_sha=self.main, merged_by=dict(login="luckievan"))
        self.review = dict(user=dict(id=7, type="User"), state="APPROVED", commit_id=self.head,
                           id=1, author_association="MEMBER")
        self.run = dict(id=42, run_attempt=1, run_number=99, head_sha=self.head, repository=repo,
                        head_repository=repo, status="completed", conclusion="success",
                        display_title=f"verify #18 main {self.base} {self.merge} 30 hosted")
        parents = [dict(sha=self.base), dict(sha=self.head)]
        self.jobs = [dict(name=name, run_id=42, head_sha=self.head, conclusion="success",
                          steps=[dict(name="Validate version PR", conclusion="success")])
                     for name in ("release", "pr-gate")]
        self.responses = {
            "git/commits/" + sha: dict(sha=sha, parents=parents, tree=dict(sha="e"*40))
            for sha in (self.main, self.merge)}
        self.responses.update({
            "branches/main": dict(commit=dict(sha=self.main)), "commits/" + self.main + "/pulls": [self.pr],
            "pulls/18": self.pr, "pulls/18/reviews?per_page=100": [self.review],
            "actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + self.head + "&per_page=100":
                dict(total_count=1, workflow_runs=[self.run]),
            "actions/runs/42/attempts/1/jobs?per_page=100": dict(total_count=2, jobs=self.jobs),
            "contents/sdk/version.json?ref=" + self.base: dict(content=base64.b64encode(b'{"version":"0.0.1"}'))})
        self.enterContext(patch.object(gate, "api", side_effect=self.responses.__getitem__))

    def check(self):
        gate.trusted(self.main, self.merge, 42)

    def test_repair_on_same_pr_and_repeated_read(self):
        with patch.dict(self.run, conclusion="failure"), self.assertRaises(ValueError):
            self.check()
        self.check()
        self.check()
        with patch.dict(self.pr["head"], sha="f"*40), self.assertRaises(ValueError):
            self.check()

    def test_invalid_evidence(self):
        merge = self.responses["git/commits/" + self.merge]
        for obj, changes in [(merge, dict(parents=merge["parents"][::-1])), (merge["tree"], dict(sha="bad")),
                             (self.pr, dict(draft=True)), (self.review, dict(commit_id=self.base)),
                             (self.review, dict(state="DISMISSED")), (self.review["user"], dict(id=4)),
                             (self.run, dict(id=43)), (self.run, dict(display_title="metadata")),
                             (self.jobs[0]["steps"][0], dict(conclusion="skipped"))]:
            with self.subTest(changes=changes), patch.dict(obj, changes), self.assertRaises(ValueError):
                self.check()

    def test_pr_has_no_release_authority(self):
        workflow = Path(".github/workflows/pr-gate.yml").read_text()
        job = workflow.split("\n  release:\n")[1].split("\n  infrastructure:")[0]
        for value in ("secrets.", "environment:", "write", "workflow_dispatch", "publish_release"):
            self.assertNotIn(value, job)
        self.assertIn("release", classify(["sdk/version.json"]))
        self.assertNotIn("release", classify(["docs/pr-speed.md"]))


class TrustedPin(unittest.TestCase):
    def setUp(self):
        self.tag = "v9.8.7"
        self.authority = "a"*40
        self.target = "b"*40
        self.enterContext(patch.object(gate, "evidence", return_value=("base", {})))
        self.values = []
        self.writes = 0
        self.enterContext(patch.dict("os.environ", {}, clear=True))
        self.enterContext(patch.object(pin, "digest", return_value="f"*64))
        self.enterContext(patch.object(pin, "git", side_effect=[
            b"base head", b"", b'{"version":"9.8.7"}', b'{"version":"9.8.6"}'] * 5))
        self.enterContext(patch.object(pin.subprocess, "check_output", return_value="luckievan"))
        self.enterContext(patch.object(pin, "api", side_effect=self.api))
        self.environment = dict(name="axiom-release-987", can_admins_bypass=False,
                                deployment_branch_policy=dict(protected_branches=False, custom_branch_policies=True),
                                protection_rules=[dict(type="branch_policy")])

    def api(self, path, body=None):
        if body:
            self.writes += 1
            self.values.append(body)
            return
        return {"branches/main": dict(commit=dict(sha=self.target)),
                "collaborators/luckievan/permission": dict(permission="admin"),
                "git/matching-refs/tags/" + self.tag: [],
                "environments/axiom-release-987": self.environment,
                "environments/axiom-release-987/deployment-branch-policies":
                    dict(total_count=1, branch_policies=[dict(type="tag", name=self.tag)]),
                "environments/axiom-release-987/variables?per_page=100":
                    dict(total_count=len(self.values), variables=self.values),
                "environments/axiom-release-987/variables/" + pin.KEY: (self.values or [None])[0]}[path]

    def test_first_create_only_then_readback(self):
        with self.assertRaises(ValueError):
            pin.configure(self.authority, self.target, self.tag, None, "c"*40, 42)
        for _ in range(2):
            pin.configure(self.authority, self.target, self.tag, self.tag, "c"*40, 42)
        self.values[0]["value"] = "wrong"
        with self.assertRaises(ValueError):
            pin.configure(self.authority, self.target, self.tag, self.tag, "c"*40, 42)
        self.assertEqual(self.writes, 1)

    def test_environment_and_digest_drift_stop(self):
        with patch.dict(self.environment, can_admins_bypass=True), self.assertRaises(ValueError):
            pin.configure(self.authority, self.target, self.tag, self.tag, "c"*40, 42)
        with patch.object(pin, "digest", side_effect=["a", "b"]), self.assertRaises(ValueError):
            pin.configure(self.authority, self.target, self.tag, self.tag, "c"*40, 42)
        self.assertEqual(self.writes, 0)
