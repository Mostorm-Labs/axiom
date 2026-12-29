import base64
import json
from pathlib import Path
import unittest
from unittest.mock import patch

from tools.ci.classify import classify
from tools.release import trusted_pin as pin, version_pr as gate


class EvidenceFixture(unittest.TestCase):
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


class VersionPR(EvidenceFixture):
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


class OwnerEvidence(EvidenceFixture):
    def setUp(self):
        from datetime import datetime, timezone, timedelta
        super().setUp()
        now = datetime.now(timezone.utc)

        def ago(seconds):
            return (now - timedelta(seconds=seconds)).strftime("%Y-%m-%dT%H:%M:%SZ")

        self.user = dict(login="luckievan", type="User", id=136231429)
        self.pr.update(number=278, title="Axiom SDK v2.10.12", user=self.user,
                       merged_by=self.user, merged_at=ago(10))
        self.pr["head"]["ref"] = "release/v2.10.12"
        self.run.update(display_title=f"verify #278 main {self.base} {self.merge} 30 hosted",
                        updated_at=ago(60), workflow_id=464187055, event="pull_request",
                        path=".github/workflows/pr-gate.yml")
        for job in self.jobs:
            job.update(status="completed", runner_id=1, run_attempt=1, completed_at=ago(61))
            job["steps"][0].update(status="completed", completed_at=ago(62))
        self.jobs[1]["steps"][0]["name"] = "Validate selected jobs"
        self.permission = dict(permission="admin", user=self.user)
        self.comments = []
        self.reviews = []
        self.responses.update({
            "contents/sdk/version.json?ref=" + self.head: dict(
                content=base64.b64encode(b'{"version":"2.10.12","buildNumber":0}')),
            "pulls/278": self.pr, "pulls/278/reviews?per_page=100": self.reviews,
            "issues/278/comments?per_page=100": self.comments,
            "collaborators/luckievan/permission": self.permission,
            f"compare/{self.base}...{self.head}?per_page=1": dict(status="ahead"),
        })
        for sha in (self.base, self.head):
            self.responses["contents/tools/release/version_pr.py?ref=" + sha] = dict(
                content=base64.b64encode(Path(gate.__file__).read_bytes()))
        self.node = dict(databaseId=17, lastEditedAt=None, isMinimized=False)
        self.enterContext(patch.object(gate.subprocess, "check_output", side_effect=lambda *a, **kw:
                                       json.dumps(dict(data=dict(node=self.node)))))
        self.comment = dict(user=self.user.copy(), id=17, node_id="node", performed_via_github_app=None,
                            created_at=ago(30), updated_at=ago(30), body=self.open_check("owner-text"))
        self.comments.append(self.comment)

    def open_check(self, mode="owner-check"):
        with patch.dict(self.pr, merged=False, state="open", mergeable=True, merge_commit_sha=self.merge), \
             patch.dict(self.responses, {"branches/main": dict(commit=dict(sha=self.base))}):
            return gate.before_merge(mode)

    def check(self):
        return gate.evidence(self.main, self.merge, 42, "2.10.12")

    def test_confirm_once_and_reread_after_merge(self):
        for value in (self.base, self.head, self.merge, "e"*40, "run=42", "attempt=1",
                      self.run["updated_at"], "v2.10.12", "#278", "1306396623"):
            self.assertIn(value, self.comment["body"])
        self.open_check()
        self.assertEqual(self.check(), self.check())
        with patch.object(gate.registry, "coordinates", return_value={gate.registry.WEB: "2.10.12"}), \
             patch.object(gate, "candidate") as candidate:
            gate.trusted(self.main, self.merge, 42)
            candidate.assert_called_once()

    def test_invalid_confirmation(self):
        early = self.run["updated_at"]
        for obj, changes in [
            (self.comment, dict(body="APPROVED")), (self.comment, dict(performed_via_github_app={"id": 1})),
            (self.comment, dict(created_at=early, updated_at=early)),
            (self.comment, dict(updated_at=self.pr["merged_at"])),
            (self.comment["user"], dict(id=1)), (self.comment["user"], dict(type="Bot")),
            (self.node, dict(isMinimized=True)), (self.node, dict(lastEditedAt=early)),
            (self.responses["contents/sdk/version.json?ref=" + self.head],
             dict(content=base64.b64encode(b'{"version":"2.10.13","buildNumber":0}'))),
            (self.responses["contents/tools/release/version_pr.py?ref=" + self.base], dict(content="")),
            (self.permission, dict(permission="write")), (self.user, dict(login="other")),
            (self.pr, dict(merged_at=self.comment["created_at"])), (self.pr, dict(title="Axiom SDK v2.10.13")),
            (self.run, dict(run_attempt=2)), (self.run, dict(status="in_progress")),
            (self.run, dict(updated_at="2020-01-01T00:00:00Z")), (self.run, dict(workflow_id=1)),
            (self.jobs[1], dict(runner_id=0)), (self.jobs[1]["steps"][0], dict(conclusion="skipped")),
            (self.jobs[0]["steps"][0], dict(conclusion="skipped")),
            (self.responses[f"compare/{self.base}...{self.head}?per_page=1"], dict(status="diverged")),
        ]:
            with self.subTest(changes=changes), patch.dict(obj, changes), self.assertRaises(ValueError):
                self.check()
        self.comments.append(self.comment)
        with self.assertRaises(ValueError):
            self.open_check()
        self.comments.clear()
        with self.assertRaises(ValueError):
            self.check()

    def test_no_reuse_or_override(self):
        self.reviews.append(dict(self.review, state="CHANGES_REQUESTED"))
        with self.assertRaises(ValueError):
            self.open_check()
        self.reviews.clear()
        page = self.responses["actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + self.head + "&per_page=100"]
        page.update(total_count=2, workflow_runs=[self.run, dict(self.run, id=43, run_number=100,
                                                               display_title="metadata #278")])
        with self.assertRaises(ValueError):
            self.check()
        with self.assertRaises(ValueError):
            self.open_check("owner-text")
        page["workflow_runs"][1]["display_title"] = self.run["display_title"]
        self.responses["actions/runs/43/attempts/1/jobs?per_page=100"] = dict(
            total_count=2, jobs=[dict(job, run_id=43) for job in self.jobs])
        with self.assertRaises(ValueError):
            self.open_check()


    def test_294_only_exact_policy_sync(self):
        self.pr.update(number=294, title="Axiom SDK v2.11.0")
        self.pr["head"]["ref"] = "release/v2.11.0"
        self.run["display_title"] = f"verify #294 main {self.base} {self.merge} 31 hosted"
        self.responses.update({
            "pulls/294": self.pr, "pulls/294/reviews?per_page=100": self.reviews,
            "contents/sdk/version.json?ref=" + self.head: dict(
                content=base64.b64encode(b'{"version":"2.11.0","buildNumber":0}')),
            "git/commits/" + self.base: dict(parents=[dict(sha=gate.REVIEWED_BASE), dict(sha="f"*40)]),
            "git/commits/" + self.head: dict(parents=[dict(sha=gate.REVIEWED_HEAD), dict(sha=self.base)]),
        })

        def tree(sha):
            return f"git/trees/{sha}?recursive=1"

        for sha in (gate.REVIEWED_HEAD, gate.REVIEWED_BASE, self.base, self.head):
            files = [dict(path="sdk/version.json", mode="100644", type="blob",
                          sha="new" if sha in (gate.REVIEWED_HEAD, self.head) else "old")]
            if sha in (self.base, self.head):
                files.extend(dict(path=p, mode="100644", type="blob", sha="policy") for p in gate.POLICY_FILES)
            self.responses[tree(sha)] = dict(tree=files, truncated=False)

        def verify():
            return gate.evidence(self.main, self.merge, 42, "2.11.0")

        for number, version in [(295, "2.11.0"), (294, "2.11.1")]:
            with self.assertRaises(ValueError):
                gate.authorized_sync(dict(self.pr, number=number), version, self.run, self.jobs)
        self.open_check("check-294")
        verify()
        for obj, changes in [
            (self.responses[tree(self.head)], dict(truncated=True)),
            (self.responses[tree(self.head)]["tree"][0], dict(sha="other")),
            (self.responses[tree(self.base)]["tree"][0], dict(mode="100755")),
            (self.responses["git/commits/" + self.head], dict(parents=[])),
            (self.responses["git/commits/" + self.base]["parents"][0], dict(sha=self.head)),
            (self.pr, dict(merged_by=dict(self.user, id=1))),
            (self.permission, dict(permission="write")),
            (self.run, dict(run_attempt=2)),
            (self.jobs[1]["steps"][0], dict(conclusion="skipped")),
            (self.jobs[0]["steps"][0], dict(conclusion="skipped")),
        ]:
            with self.subTest(changes=changes), patch.dict(obj, changes), self.assertRaises(ValueError):
                verify()
        self.reviews.append(dict(self.review, state="CHANGES_REQUESTED"))
        with self.assertRaises(ValueError):
            verify()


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
