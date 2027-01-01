import base64
import json
import os
from pathlib import Path
import tempfile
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
            "git/commits/" + sha: dict(sha=sha, parents=parents, tree=dict(sha="e"*40), verification=dict(verified=True))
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
    def setUp(self):
        super().setUp()
        # This exercises the historical version-specific handoff, not the
        # current fixed-environment candidate path.
        self.version = '2.12.2'
        self.pr['title'] = 'Axiom SDK v' + self.version
        self.pr['head']['ref'] = 'release/v' + self.version
        self.run.update(event="pull_request", updated_at="2026-01-01T00:00:00Z")
        self.pr.update(merged_by=dict(login="luckievan", type="User", id=gate.OWNER_ID),
                       merged_at="2026-01-02T00:00:00Z")
        self.review.update(submitted_at="2026-01-01T00:00:00Z")
        self.responses["collaborators/luckievan/permission"] = dict(permission="admin", user=self.pr["merged_by"])
        self.responses["git/commits/" + self.head] = dict(tree=dict(sha="e"*40))
        self.validate = self.enterContext(patch.object(gate, "owner_validation"))
        self.jobs[1]["steps"][0]["name"] = "Validate selected jobs"
        self.jobs.append(dict(name="sdk / SDK web", run_id=42, head_sha=self.head, conclusion="success",
                              steps=[dict(name="Build, test and verify package consumer", conclusion="success")]))
        self.responses["actions/runs/42/attempts/1/jobs?per_page=100"]["total_count"] = 3


    def check(self):
        from types import SimpleNamespace
        original_path = Path
        def fixture_path(value):
            if value == 'sdk/version.json':
                return SimpleNamespace(read_text=lambda: json.dumps(dict(version=self.version, buildNumber=0)))
            return original_path(value)
        packages = {gate.registry.WEB:self.version, gate.registry.PROTOCOL:self.version}
        with patch.object(gate, 'Path', side_effect=fixture_path), \
             patch.object(gate.registry, 'coordinates', return_value=packages):
            gate.trusted(self.main, self.merge, 42)

    def test_web_evidence_accepts_no_approval(self):
        self.responses["pulls/18/reviews?per_page=100"] = []
        self.jobs[:] = [
            dict(name="sdk / SDK web", run_id=42, head_sha=self.head, conclusion="success",
                 steps=[dict(name="Build, test and verify package consumer", conclusion="success")]),
            dict(name="pr-gate", run_id=42, head_sha=self.head, conclusion="success",
                 steps=[dict(name="Validate selected jobs", conclusion="success")]),
        ]
        self.responses["actions/runs/42/attempts/1/jobs?per_page=100"]["total_count"] = 2
        self.check()
        with patch.dict(self.jobs[0]["steps"][0], conclusion="skipped"), self.assertRaises(ValueError):
            self.check()
        with patch.dict(self.jobs[1], conclusion="failure"), self.assertRaises(ValueError):
            self.check()

    def test_static_gate_uses_original_verification_after_title_edit(self):
        history = self.responses["actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + self.head + "&per_page=100"]
        history.update(total_count=2, workflow_runs=[self.run, self.run | {
            "id": 43, "run_number": 100, "display_title": self.run["display_title"].replace("verify", "metadata", 1)}])
        classify, gate, identity = self.jobs
        classify["name"] = "classify"
        classify["steps"][0]["name"] = "Retain comparison for this attempt"
        identity["name"] = "identity"
        identity["steps"][0]["name"] = "Validate synchronized SDK version"
        self.check()
        with patch.dict(identity["steps"][0], conclusion="skipped"), self.assertRaises(ValueError):
            self.check()

    def test_fixed_candidate_needs_only_exact_version_sync(self):
        from tools.ci import version_scope
        base = {"version": "1.2.2"}
        current = {"version": "1.3.0", "buildNumber": 0}
        pr = dict(self.pr, title="Axiom SDK v1.3.0", merged=False)
        pr["head"] = dict(pr["head"], ref="release/v1.3.0")
        coords = {gate.registry.WEB: "1.3.0", gate.registry.PROTOCOL: "1.3.0"}
        with patch.object(version_scope, "validate_checkout"), \
                patch.object(version_scope, "synchronized", return_value=True) as scope, \
                patch.object(gate.registry, "coordinates", return_value=coords):
            gate.fixed_candidate(base, current, pr, ["sdk/version.json"])
            scope.assert_called_once_with(["sdk/version.json"], self.base, self.head)
        pr["title"] = "Prepare next SDK"
        pr["head"]["ref"] = "release/next-sdk"
        with patch.object(version_scope, "validate_checkout"), \
                patch.object(version_scope, "synchronized", return_value=True), \
                patch.object(gate.registry, "coordinates", return_value=coords):
            gate.fixed_candidate(base, current, pr, ["sdk/version.json"])
        with patch.object(version_scope, "validate_checkout"), \
                patch.object(version_scope, "synchronized", return_value=False), \
                patch.object(gate.registry, "coordinates", return_value=coords), self.assertRaises(ValueError):
            gate.fixed_candidate(base, current, pr, ["sdk/version.json", "engine.cpp"])

    def test_preflight_preserves_legacy_path_for_non_version_changes(self):
        from tools.ci import version_scope
        from tools.release import continuation
        def git(args, **kwargs):
            if args[1] == "rev-parse":
                return f"{self.merge} {self.base} {self.head}"
            if "show" in args:
                return b'{"version":"0.0.1"}'
            if "diff" in args:
                return b"sdk/version.json\0"
            raise AssertionError(args)
        with tempfile.TemporaryDirectory() as directory:
            event = Path(directory) / "event.json"
            event.write_text(json.dumps({"pull_request": self.pr}))
            with patch.dict(os.environ, {"GITHUB_EVENT_PATH": str(event), "GITHUB_SHA": self.merge}), \
                    patch.object(gate.subprocess, "check_output", side_effect=git), \
                    patch.object(gate, "fixed_candidate") as fixed, patch.object(gate, "candidate") as legacy, \
                    patch.object(continuation, "check_workflows") as workflows:
                with patch.object(version_scope, "synchronized", return_value=True):
                    gate.preflight()
                fixed.assert_called_once()
                legacy.assert_not_called()
                workflows.assert_not_called()
                with patch.object(version_scope, "synchronized", return_value=False):
                    gate.preflight()
                legacy.assert_called_once()
                workflows.assert_called_once()

    def test_maintainer_is_not_an_approval(self):
        permission = self.responses["collaborators/luckievan/permission"]
        self.check()
        self.validate.assert_called_once()
        for obj, changes in [(permission, dict(permission="write")),
                             (permission, dict(user=dict(login="admin", type="User", id=11))),
                             (self.responses["git/commits/" + self.main]["verification"], dict(verified=False))]:
            with patch.dict(obj, changes), self.assertRaises(ValueError):
                self.check()
        self.responses["pulls/18/reviews?per_page=100"].clear()
        self.check()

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
                             (self.pr, dict(draft=True)),
                             (self.run, dict(id=43)), (self.run, dict(display_title="metadata")),
                             (self.jobs[2]["steps"][0], dict(conclusion="skipped"))]:
            with self.subTest(changes=changes), patch.dict(obj, changes), self.assertRaises(ValueError):
                self.check()

    def test_pr_has_no_release_authority(self):
        workflow = Path(".github/workflows/pr-gate.yml").read_text()
        job = workflow.split("\n  release:\n")[1].split("\n  infrastructure:")[0]
        for value in ("secrets.", "environment:", "write", "workflow_dispatch", "publish_release"):
            self.assertNotIn(value, job)
        self.assertIn("web", classify(["sdk/version.json"]))
        self.assertNotIn("release", classify(["docs/pr-speed.md"]))

    def test_source_and_rotation(self):
        policy, head = self.base, self.head
        self.version = "2.12.1"
        user = self.pr["merged_by"]
        self.pr.update(user=user, title="Axiom SDK v2.12.1")
        self.pr["head"]["ref"] = "release-review/v2.12.1"
        self.responses["contents/sdk/version.json?ref=" + gate.SOURCE] = dict(
            content=base64.b64encode(b'{"version":"2.12.1","buildNumber":0}'))
        self.responses["contents/sdk/version.json?ref=" + gate.PREVIOUS] = dict(
            content=base64.b64encode(b'{"version":"2.12.0"}'))
        for n, base, tip, tested, result, tree, checks, date in (
                (312, gate.PREVIOUS, gate.ORIGINAL, gate.TESTED, gate.SOURCE, gate.TREE, 52664409119, "01"),
                (315, gate.SOURCE, "3"*40, "4"*40, policy, "5"*40, 123, "02")):
            control = n == 315
            actor = user if control else dict(id=27603449, login="Liar0320", type="User")
            ref = "luckievan/ci-115-reviewed-renewal" if control else "release/v2.12.1"
            self.responses[f"pulls/{n}"] = dict(
                self.pr, number=n, base=dict(self.pr["base"], sha=base), head=dict(self.pr["head"], sha=tip, ref=ref),
                merge_commit_sha=result, merged_by=actor, merged_at=f"2025-12-{date}T12:00:00Z")
            self.responses[f"pulls/{n}/reviews?per_page=100"] = [] if control else [dict(id=1, state="COMMENTED")]
            for sha in (tip, result, tested):
                self.responses["git/commits/" + sha] = dict(
                    sha=sha, parents=[dict(sha=base), dict(sha=tip)], tree=dict(sha=tree),
                    verification=dict(verified=True))
            run = dict(self.run, id=checks, head_sha=tip, workflow_id=464187055,
                       path=".github/workflows/pr-gate.yml", updated_at=f"2025-12-{date}T10:00:00Z",
                       display_title=f"verify #{n} main {base} {tested} 6 hosted")
            self.responses["actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + tip +
                           "&per_page=100"] = dict(total_count=1, workflow_runs=[run])
            self.responses[f"actions/runs/{checks}/attempts/1/jobs?per_page=100"] = dict(
                total_count=len(self.jobs), jobs=[dict(j, head_sha=tip, run_id=checks) for j in self.jobs])
        paths = gate.CONTROL | set(gate.ROTATION) | {"sdk/version.json"}
        for ref in (gate.SOURCE, policy, head):
            files = []
            for path in paths:
                value = "initial"
                if ref != gate.SOURCE and path in gate.CONTROL:
                    value = "policy"
                if ref == head and path in gate.ROTATION:
                    value = "changed"
                files.append(dict(mode="100644", type="blob", path=path, sha=value))
            self.responses[f"git/trees/{ref}?recursive=1"] = dict(truncated=False, tree=files)
        for ref, suffix in ((policy, "A"), (head, "B")):
            for path in gate.ROTATION:
                slot = "      AXIOM_XFER_" + self.version.replace(".", "") + "_" + suffix*32 + ":"
                self.responses[f"contents/{path}?ref={ref}"] = dict(content=base64.b64encode(slot.encode()))

        import os
        import tempfile
        root = self.enterContext(tempfile.TemporaryDirectory())
        original = Path(root) / "review.json"
        record = dict(repo=gate.RID, version="2.12.1", source=gate.SOURCE, pr=315, head=tip, tested=tested,
                      tree=tree, checks=123, attempt=1, decision="approved", review="ctx_123456789abc",
                      at="2025-12-02T11:00:00Z")

        def encode(data):
            return json.dumps(data, sort_keys=True, separators=(",", ":"))

        raw = encode(record)
        original.write_bytes(raw.encode())
        self.enterContext(patch.dict(os.environ, dict(AXIOM_CONTROL_REVIEW_FILE=str(original)), clear=True))
        self.enterContext(patch.object(pin, "restricted"))
        item = dict(name="AXIOM_CONTROL_315", value=raw, created_at=record["at"], updated_at=record["at"])
        self.responses["environments/axiom-release-2121/variables/AXIOM_CONTROL_315"] = item
        for scope in ("variables", "organization-variables"):
            self.responses["actions/" + scope + "?per_page=100"] = dict(total_count=0, variables=[])
        self.responses[f"git/trees/{tip}?recursive=1"] = self.responses[f"git/trees/{policy}?recursive=1"]
        with patch.dict(self.responses["pulls/315"], merged=False, state="open", mergeable=True,
                        merge_commit_sha=tested, merged_at=None), patch.dict(
                self.responses, {"branches/main": dict(commit=dict(sha=gate.SOURCE))}), patch.object(
                gate.subprocess, "check_output", side_effect=[tip, b""]):
            self.assertEqual(gate.control_check(), tip)

        def source():
            return gate.evidence(self.main, self.merge, 42, self.version)

        self.assertEqual(source()[0], policy)
        with self.assertRaises(ValueError):
            gate.original_source(policy, head, "2.12.2")
        sdk = next(x for x in files if x["path"] == "sdk/version.json")
        with patch.dict(os.environ, GITHUB_ACTIONS="true", GITHUB_EVENT_NAME="push",
                        GITHUB_REF="refs/tags/v2.12.1", GITHUB_REF_PROTECTED="true", CONTROL_315=raw):
            self.assertEqual(source()[0], policy)
            for change in (dict(head=gate.ORIGINAL), dict(tree="0"*40), dict(checks=124), dict(attempt=2),
                           dict(decision="revoked"), dict(tested=tip), dict(source=policy),
                           dict(at="2025-12-02T09:00:00Z"), dict(at="2025-12-02T12:00:00Z")):
                with patch.dict(os.environ, CONTROL_315=encode(dict(record, **change))), self.assertRaises(ValueError):
                    source()
            with patch.dict(os.environ, CONTROL_315=""), self.assertRaises(ValueError):
                source()
        for n in (312, 315):
            with patch.dict(self.responses, {f"pulls/{n}/reviews?per_page=100":
                                             [dict(self.review, state="CHANGES_REQUESTED")]}), self.assertRaises(ValueError):
                source()
        for obj, change in [(item, dict(value=encode(dict(record, review="ctx_aaaaaaaaaaaa")))),
                            (item, dict(updated_at="2025-12-02T11:01:00Z")),
                            (run, dict(run_attempt=2)),
                            (self.responses["pulls/312"]["merged_by"], dict(id=1)),
                            (self.responses["pulls/315"], dict(merge_commit_sha=self.main)),
                            (self.responses["git/commits/" + gate.TESTED]["tree"], dict(sha="bad")),
                            (self.responses["collaborators/luckievan/permission"], dict(permission="write")),
                            (sdk, dict(sha="extra")), (self.run, dict(run_attempt=2)),
                            (self.responses["git/commits/" + self.merge]["tree"], dict(sha="other")),
                            (self.responses[f"git/trees/{policy}?recursive=1"], dict(truncated=True)),
                            (self.responses[f"contents/{gate.ROTATION[1]}?ref={head}"],
                             self.responses[f"contents/{gate.ROTATION[1]}?ref={policy}"])]:
            with self.subTest(change=change), patch.dict(obj, change), self.assertRaises(ValueError):
                source()
            with patch.dict(obj, change), self.assertRaises(ValueError):
                gate.trusted(self.main, self.merge, 42)

    def test_control_checkout_rejects_extra_file_or_reused_slot(self):
        from tools.release import continuation
        paths = list(gate.ROTATION)
        slots = dict(base="A", target="B")

        def git(command, *args):
            if command == "diff":
                return b"" if "--" in args else "\n".join(paths).encode()
            if command == "ls-tree":
                return b"100644 blob fixture"
            ref, path = args[-1].split(":")
            if path == "sdk/version.json":
                return b'{"version":"2.12.1"}'
            return ("      AXIOM_XFER_2121_" + slots[ref]*32 + ":").encode()

        with patch.object(continuation, "git", side_effect=git):
            continuation.check_workflows("base", "target", "v2.12.1")
            with patch.dict(slots, target="A"), self.assertRaises(ValueError):
                continuation.check_workflows("base", "target", "v2.12.1")
            paths.append("sdk/version.json")
            with self.assertRaises(ValueError):
                continuation.check_workflows("base", "target", "v2.12.1")

    def test_mixed_workflow_edit_preserves_ordinary_checks(self):
        from tools.ci import classify as planner
        paths = (*gate.ROTATION, "docs/other.md")
        with patch.object(planner, "find_merge_base", return_value="base"), \
             patch.object(planner, "diff_paths", return_value=paths), \
             patch.object(planner, "routing_changes", return_value=set()):
            result = planner.plan("base", "head")
        self.assertEqual(set(result["selected"]), planner.classify(paths))
        self.assertNotIn("identity", result["selected"])

    def test_rotation_requires_all_version_checks(self):
        from tools.ci import classify as planner
        with patch.object(planner, "find_merge_base", return_value="base"), \
             patch.object(planner, "diff_paths", return_value=gate.ROTATION), \
             patch.object(planner, "routing_changes", return_value=set()):
            result = planner.plan("base", "head")
        self.assertTrue(planner.VERSION_CHECKS <= set(result["selected"]))
        self.assertEqual(len(result["reasons"]), 3)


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

    def test_review_requires_real_approval_and_live_admin_without_legacy_comment(self):
        number = 801
        admin = self.user
        self.pr.update(number=number, merged_by=admin, user=dict(id=45, type="User"))
        self.review["submitted_at"] = self.run["updated_at"]
        self.reviews.append(self.review)
        self.jobs.append(dict(name="sdk / SDK web", run_id=42, head_sha=self.head, conclusion="success",
                              run_attempt=1, runner_id=1, status="completed", completed_at=self.run["updated_at"],
                              steps=[dict(name="Build, test and verify package consumer", conclusion="success",
                                          status="completed", completed_at=self.run["updated_at"])]))
        self.responses["actions/runs/42/attempts/1/jobs?per_page=100"]["total_count"] = 3
        self.run["display_title"] = self.run["display_title"].replace("#278", "#801")
        self.responses.update({
            "pulls/801": self.pr, "pulls/801/reviews?per_page=100": self.reviews,
            "git/commits/" + self.head: dict(tree=dict(sha="e"*40)),
            "git/matching-refs/tags/v2.10.12": [], "git/matching-refs/heads/v2.10.12": [],
            "releases?per_page=100": [], "actions/runs?branch=v2.10.12": dict(total_count=0)})
        with patch.dict(self.pr, merged=False, state="open", mergeable=True, merge_commit_sha=self.merge), \
             patch.dict(self.responses, {"branches/main": dict(commit=dict(sha=self.base))}):
            gate.before_merge("review-check", number, "luckievan")
            with patch.dict(self.responses, {"git/matching-refs/tags/v2.10.12": [{}]}), self.assertRaises(ValueError):
                gate.before_merge("review-check", number, "luckievan")
        self.check()
        with patch.dict(self.permission, permission="write"), self.assertRaises(ValueError):
            self.check()
        self.reviews.clear()
        self.check()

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


class OperatorPreflight(unittest.TestCase):
    def test_staging_uses_only_reviewed_code_and_target_data(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory, patch.object(pin, "git") as git:
            git.side_effect = lambda op, kind, spec: spec.encode()
            root = Path(directory)
            pin.stage_reviewed(root, "reviewed", "target")
            files = [p for p in root.rglob("*") if p.is_file()]
            self.assertEqual(len(files), 9)
            for path in files:
                origin = "reviewed" if path.name in pin.FILES else "target"
                self.assertEqual(path.read_text(), origin + ":" + path.relative_to(root).as_posix())

    def test_shim_and_wrong_checkout_fail_before_network(self):
        root = str(Path(pin.__file__).resolve().parents[2]).encode()
        with patch.object(pin.shutil, "which", return_value="npm.cmd"), \
             patch.object(pin.subprocess, "run") as run:
            for state in ([root, b"target"], [root, b"base", b"dirty"], [root, b"base", b""]):
                with patch.object(pin, "git", side_effect=state), self.assertRaises(ValueError):
                    pin.read_only_preflight("base", "tools", "target", "v2.12.1")
            run.assert_not_called()


class TrustedPin(unittest.TestCase):
    def setUp(self):
        self.tag = "v9.8.7"
        self.authority = "a"*40
        self.target = "b"*40
        self.enterContext(patch.object(gate, "evidence", return_value=("base", {})))
        self.prepare = self.enterContext(patch.object(pin, "read_only_preflight"))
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

    def test_equal_version_rechecks_rotation_and_occupancy_before_write(self):
        from tools.release import continuation
        pr = dict(head=dict(ref="release/v9.8.7"))
        same = b'{"version":"9.8.7"}'

        def check():
            with patch.object(gate, "evidence", return_value=("base", pr)), \
                 patch.object(pin, "git", side_effect=[b"base head", b"", same, same]):
                pin.configure(self.authority, self.target, self.tag, self.tag, "c"*40, 42)

        with self.assertRaises(ValueError):
            check()
        pr["head"]["ref"] = "release-review/v9.8.7"
        with patch.object(continuation, "check_workflows", side_effect=ValueError), self.assertRaises(ValueError):
            check()
        with patch.object(continuation, "check_workflows"), patch.object(gate, "unpublished") as free:
            free.side_effect = ValueError
            with self.assertRaises(ValueError):
                check()
            self.assertEqual(self.writes, 0)
            free.side_effect = None
            check()
            self.assertEqual(self.writes, 1)

    def test_failed_registry_probe_cannot_create_pin(self):
        self.prepare.side_effect = ValueError
        with self.assertRaises(ValueError):
            pin.configure(self.authority, self.target, self.tag, self.tag, "c"*40, 42)
        self.assertEqual(self.writes, 0)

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
