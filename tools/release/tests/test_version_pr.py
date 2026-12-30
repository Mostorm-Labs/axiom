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
        self.run.update(event="pull_request", updated_at="2026-01-01T00:00:00Z")
        self.pr.update(merged_by=dict(login="luckievan", type="User", id=gate.OWNER_ID),
                       merged_at="2026-01-02T00:00:00Z")
        self.review.update(submitted_at="2026-01-01T00:00:00Z")
        self.responses["collaborators/luckievan/permission"] = dict(permission="admin", user=self.pr["merged_by"])
        self.responses["git/commits/" + self.head] = dict(tree=dict(sha="e"*40))
        self.validate = self.enterContext(patch.object(gate, "owner_validation"))

    def test_maintainer_and_no_objections(self):
        permission = self.responses["collaborators/luckievan/permission"]
        self.check()
        self.validate.assert_called_once()
        for obj, changes in [(permission, dict(permission="write")),
                             (permission, dict(user=dict(login="admin", type="User", id=11))),
                             (self.review, dict(state="CHANGES_REQUESTED")),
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
                             (self.pr, dict(draft=True)), (self.review, dict(state="UNKNOWN")), (self.run, dict(run_attempt=2)),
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

    def test_source_and_rotation(self):
        policy, head = self.base, self.head
        self.version = "2.12.1"
        user = self.pr["merged_by"]
        self.pr.update(user=user, title="Axiom SDK v2.12.1")
        self.pr["head"]["ref"] = "release-review/v2.12.1-verified"
        self.responses["pulls/18/reviews?per_page=100"] = []
        self.responses[f"commits/{policy}/pulls"] = [dict(number=317)]
        self.responses["contents/sdk/version.json?ref=" + gate.SOURCE] = dict(
            content=base64.b64encode(b'{"version":"2.12.1","buildNumber":0}'))
        self.responses["contents/sdk/version.json?ref=" + gate.PREVIOUS] = dict(
            content=base64.b64encode(b'{"version":"2.12.0"}'))
        for n, base, tip, tested, result, tree, checks, date in (
                (312, gate.PREVIOUS, gate.ORIGINAL, gate.TESTED, gate.SOURCE, gate.TREE, 52664409119, "01"),
                (318, gate.CONTROL_MERGE, gate.ROUTE_HEAD, gate.ROUTE_TESTED, gate.ROUTE_MERGE,
                 gate.ROUTE_TREE, gate.ROUTE_RUN, "03"),
                (319, gate.ROUTE_MERGE, gate.DETAIL_HEAD, gate.DETAIL_TESTED, gate.DETAIL_MERGE,
                 gate.DETAIL_TREE, gate.DETAIL_RUN, "03"),
                (320, gate.DETAIL_MERGE, gate.DECISION_HEAD, gate.DECISION_TESTED, gate.DECISION_MERGE,
                 gate.DECISION_TREE, gate.DECISION_RUN, "03"),
                (321, gate.DECISION_MERGE, gate.CA_HEAD, gate.CA_TESTED, gate.CA_MERGE,
                 gate.CA_TREE, gate.CA_RUN, "03"),
                (323, gate.CA_MERGE, gate.PERF_HEAD, gate.PERF_TESTED, gate.PERF_MERGE,
                 gate.PERF_TREE, 52730875175, "03"),
                (322, gate.PERF_MERGE, gate.SCHED_HEAD, gate.SCHED_TESTED, gate.SCHED_MERGE,
                 gate.SCHED_TREE, gate.SCHED_RUN, "03"),
                (324, gate.SCHED_MERGE, gate.ROTATION_HEAD, gate.ROTATION_TESTED, gate.ROTATION_MERGE,
                 gate.ROTATION_TREE, gate.ROTATION_RUN, "03"),
                (325, gate.ROTATION_MERGE, gate.HOST_HEAD, gate.HOST_TESTED, gate.HOST_MERGE,
                 gate.HOST_TREE, gate.HOST_RUN, "03"),
                (317, gate.HOST_MERGE, "7"*40, "8"*40, policy, "9"*40, 124, "03"),
                (315, gate.SOURCE, "3"*40, "4"*40, gate.CONTROL_MERGE, "5"*40, 123, "02")):
            control = n != 312
            actor = user if control else dict(id=27603449, login="Liar0320", type="User")
            ref = "luckievan/ci-115-reviewed-renewal" if control else "release/v2.12.1"
            if n == 317:
                ref = "ci-126-mosapi-readonly"
            if n == 318:
                ref = "fix-apple-request"
            if n == 319:
                ref = "fix-apple-pr-contract"
            if n == 320:
                ref = "fix-apple-decision"
            if n == 321:
                ref = "fix-apple-worker-ca"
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
            if n == 317:
                run["display_title"] = f"verify #317 main {base} {tested} 8 review"
                parent = run
            if n == 318:
                self.responses["pulls/318"]["changed_files"] = 3
                run.update(run_number=343, display_title=f"verify #318 main {base} {tested} 3 hosted")
                route_run = run
            if n == 319:
                self.responses["pulls/319"]["changed_files"] = 2
                run.update(run_number=345, display_title=f"verify #319 main {base} {tested} 2 hosted")
                detail_run = run
            self.responses["actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + tip +
                           "&per_page=100"] = dict(total_count=1, workflow_runs=[run])
            if n == 320:
                self.responses["pulls/320"]["changed_files"] = 2
                run.update(run_number=347, display_title=f"verify #320 main {base} {tested} 2 hosted")
                decision_run = run
            self.responses["actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + tip +
                           "&per_page=100"] = dict(total_count=1, workflow_runs=[run])
            if n == 321:
                self.responses["pulls/321"]["changed_files"] = 2
                run.update(run_number=349, display_title=f"verify #321 main {base} {tested} 2 hosted")
                ca_run = run
            self.responses["actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + tip +
                           "&per_page=100"] = dict(total_count=1, workflow_runs=[run])
            self.responses[f"actions/runs/{checks}/attempts/1/jobs?per_page=100"] = dict(
                total_count=2, jobs=[dict(j, head_sha=tip, run_id=checks) for j in self.jobs])
            if n == 323:
                self.responses["pulls/323"].update(changed_files=64)
                self.responses["pulls/323"]["head"]["ref"] = "luckievan/axiom-web-fullscreen"
                for number, seq, kind in ((52730875175, 357, "verify"), (52730897578, 358, "metadata")):
                    self.responses[f"actions/runs/{number}/attempts/1"] = dict(
                        run, id=number, run_number=seq, conclusion="failure",
                        created_at="2025-12-03T11:00:00Z", updated_at="2025-12-03T13:00:00Z",
                        display_title=f"{kind} #323 main {base} {tested} 64 hosted")
            if n in (322, 324, 325):
                self.responses[f"pulls/{n}"]["changed_files"] = 2
                self.responses[f"pulls/{n}"]["head"]["ref"] = (
                    "fix-reviewed-node-groups" if n == 322 else "fix-apple-rotation" if n == 324 else "fix-rotation-apple-host")
                run.update(run_number={322: 359, 324: 360, 325: 361}[n],
                           display_title=f"verify #{n} main {base} {tested} 2 hosted")
                artifact, digest, expected = gate.NEW_PLANS[n]
                self.responses[f"actions/artifacts/{artifact}"] = dict(
                    id=artifact, name="pr-plan-1", expired=False, digest=digest,
                    workflow_run=dict(id=checks, head_sha=tip))
                count = 83 if n == 322 else 37
                self.responses[f"actions/runs/{checks}/attempts/1/jobs?per_page=100"] = dict(
                    total_count=count, jobs=[dict(name=name, conclusion="success", run_id=checks,
                        run_attempt=1, head_sha=tip, id=job_id,
                        steps=[dict(name="Validate selected jobs", conclusion="success")])
                        for name, job_id in expected.items()] +
                        [dict(conclusion="skipped") for _ in range(count - len(expected))])
        route_jobs = self.responses[f"actions/runs/{gate.ROUTE_RUN}/attempts/1/jobs?per_page=100"]
        route_jobs.update(total_count=37, jobs=[dict(name=name, conclusion="success", run_id=gate.ROUTE_RUN,
            run_attempt=1, head_sha=gate.ROUTE_HEAD, id=163110395143 if name == "pr-gate" else i,
            steps=[dict(name="Validate selected jobs", conclusion="success")])
            for i, name in enumerate(("classify", "ci", "pr-gate"))] + [dict(conclusion="skipped") for _ in range(34)])
        detail_jobs = self.responses[f"actions/runs/{gate.DETAIL_RUN}/attempts/1/jobs?per_page=100"]
        detail_jobs.update(total_count=37, jobs=[dict(name=name, conclusion="success", run_id=gate.DETAIL_RUN,
            run_attempt=1, head_sha=gate.DETAIL_HEAD, id=163119659145 if name == "pr-gate" else i,
            steps=[dict(name="Validate selected jobs", conclusion="success")])
            for i, name in enumerate(("classify", "ci", "pr-gate"))] + [dict(conclusion="skipped") for _ in range(34)])
        decision_jobs = self.responses[f"actions/runs/{gate.DECISION_RUN}/attempts/1/jobs?per_page=100"]
        decision_jobs.update(total_count=37, jobs=[dict(name=name, conclusion="success", run_id=gate.DECISION_RUN,
            run_attempt=1, head_sha=gate.DECISION_HEAD, id=163133103378 if name == "pr-gate" else i,
            steps=[dict(name="Validate selected jobs", conclusion="success")])
            for i, name in enumerate(("classify", "ci", "pr-gate"))] + [dict(conclusion="skipped") for _ in range(34)])
        self.responses["git/commits/" + "7"*40]["parents"] = [dict(sha=gate.SYNC)]
        self.responses["git/commits/" + gate.OLD_HEAD] = dict(sha=gate.OLD_HEAD,
            parents=[dict(sha="b4615ad6f5db04062c863266133f446ebf75d0b3")], tree=dict(sha=gate.OLD_TREE))
        ca_jobs = self.responses[f"actions/runs/{gate.CA_RUN}/attempts/1/jobs?per_page=100"]
        ca_jobs.update(total_count=60, jobs=[dict(name=name, conclusion="success", run_id=gate.CA_RUN,
            run_attempt=1, head_sha=gate.CA_HEAD, id=job_id,
            steps=[dict(name="Validate selected jobs", conclusion="success")])
            for name, job_id in gate.CA_JOBS.items()] + [dict(conclusion="skipped") for _ in range(51)])
        plan = dict(id=18225492412, name="pr-plan-1", expired=False, digest=gate.CA_PLAN_DIGEST,
                    workflow_run=dict(id=gate.CA_RUN, head_sha=gate.CA_HEAD))
        self.responses["actions/artifacts/18225492412"] = plan
        sync = dict(sha=gate.SYNC, parents=[dict(sha=gate.OLD_HEAD), dict(sha=gate.HOST_MERGE)],
                    tree=dict(sha=gate.SYNC_TREE))
        self.responses["git/commits/" + gate.SYNC] = sync
        route_paths = {".github/workflows/pr-apple-controller.yml", ".github/routing/pr_apple.py",
                       "tools/ci/test_pr_apple.py"}
        paths = {".github/workflows/pr-apple-local.yml"} | route_paths | gate.CONTROL | gate.EXTENSION | set(gate.ROTATION) | {"sdk/version.json"}
        scheduler = {"tools/ci/mac_schedule.py", "tools/ci/test_mac_schedule.py"}
        planner = {"tools/ci/impact.py", "tools/ci/test_impact.py"}
        paths |= planner | scheduler | {"sdk/web/axiom.mjs"}
        for ref in (gate.SOURCE, gate.CONTROL_MERGE, gate.ROUTE_MERGE, gate.DETAIL_MERGE, gate.DECISION_MERGE, gate.CA_MERGE, gate.PERF_MERGE, gate.SCHED_MERGE, gate.ROTATION_MERGE, gate.HOST_MERGE, policy, head):
            if ref == policy:
                paths |= gate.ADDITIONS
            files = []
            for path in paths:
                value = "route" if ref in (gate.ROUTE_MERGE, gate.DETAIL_MERGE, gate.DECISION_MERGE, gate.CA_MERGE, gate.PERF_MERGE, gate.SCHED_MERGE, gate.ROTATION_MERGE, gate.HOST_MERGE, policy, head) and path in route_paths else "initial"
                if ref in (gate.DETAIL_MERGE, gate.DECISION_MERGE, gate.CA_MERGE, gate.PERF_MERGE, gate.SCHED_MERGE, gate.ROTATION_MERGE, gate.HOST_MERGE, policy, head) and path in {".github/routing/pr_apple.py", "tools/ci/test_pr_apple.py"}:
                    value = "detail"
                if ref in (gate.DECISION_MERGE, gate.CA_MERGE, gate.PERF_MERGE, gate.SCHED_MERGE, gate.ROTATION_MERGE, gate.HOST_MERGE, policy, head) and path in {".github/routing/pr_apple.py", "tools/ci/test_pr_apple.py"}:
                    value = "decision"
                if ref in (gate.CA_MERGE, gate.PERF_MERGE, gate.SCHED_MERGE, gate.ROTATION_MERGE, gate.HOST_MERGE, policy, head) and path in {".github/workflows/pr-apple-local.yml", "tools/ci/test_pr_apple.py"}:
                    value = "ca"
                if ref in (gate.PERF_MERGE, gate.SCHED_MERGE, gate.ROTATION_MERGE, gate.HOST_MERGE, policy, head) and path == "sdk/web/axiom.mjs":
                    value = "perf"
                if ref in (gate.SCHED_MERGE, gate.ROTATION_MERGE, gate.HOST_MERGE, policy, head) and path in scheduler:
                    value = "scheduler"
                if ref in (gate.ROTATION_MERGE, gate.HOST_MERGE, policy, head) and path in {".github/routing/pr_apple.py", "tools/ci/test_pr_apple.py"}:
                    value = "rotation"
                if ref in (gate.HOST_MERGE, policy, head) and path in planner:
                    value = "planner"
                if ref != gate.SOURCE and path in gate.CONTROL:
                    value = "policy"
                if ref in (policy, head) and path in gate.EXTENSION:
                    value = "extended"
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
        self.responses[f"git/trees/{tip}?recursive=1"] = self.responses[f"git/trees/{gate.CONTROL_MERGE}?recursive=1"]
        with patch.dict(self.responses["pulls/315"], merged=False, state="open", mergeable=True,
                        merge_commit_sha=tested, merged_at=None), patch.dict(
                self.responses, {"branches/main": dict(commit=dict(sha=gate.SOURCE))}), patch.object(
                gate.subprocess, "check_output", side_effect=[tip, b""]):
            self.assertEqual(gate.control_check(), tip)

        self.responses["deployments?environment=sdk-mosapi-v2.12.1&per_page=1"] = []
        deliveries = dict(total_count=1, workflow_runs=[dict(status="completed", id=9)])
        self.responses["actions/workflows/sdk-mosapi.yml/runs?per_page=100"] = deliveries
        now = gate.datetime.now(gate.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        bot = dict(login="github-actions[bot]")
        child = dict(parent, id=501, actor=bot, triggering_actor=bot, head_sha=gate.HOST_MERGE,
                     head_branch="main", display_title="Apple worker 124 bundle " + "8"*40)
        worker = dict(name="local bundle", run_id=501, run_attempt=1, head_sha=gate.HOST_MERGE,
                      conclusion="success", runner_id=666, runner_group_id=1, runner_group_name="default",
                      runner_name="mac-ci-arm64-03-Gin", labels=["self-hosted", "macOS", "ARM64", "mac-ci-arm64-03"])
        self.responses["actions/workflows/pr-apple-local.yml/runs?event=workflow_dispatch&head_sha=" +
                       gate.HOST_MERGE + "&per_page=100"] = dict(total_count=1, workflow_runs=[child])
        self.responses["actions/runs/501/attempts/1/jobs?per_page=100"] = dict(total_count=1, jobs=[worker])
        self.run["display_title"] = f"verify #18 main {policy} {self.merge} 3 review"
        candidate_child = dict(child, id=502, head_sha=policy, display_title="Apple worker 42 bundle " + self.merge)
        candidate_worker = dict(worker, run_id=502, head_sha=policy)
        self.responses["actions/workflows/pr-apple-local.yml/runs?event=workflow_dispatch&head_sha=" +
                       policy + "&per_page=100"] = dict(total_count=1, workflow_runs=[candidate_child])
        self.responses["actions/runs/502/attempts/1/jobs?per_page=100"] = dict(total_count=1, jobs=[candidate_worker])
        current = dict(self.responses["pulls/317"], state="open", merged=False)
        variables = dict(AXIOM_APPLE_POOL="reviewed-existing-v1", AXIOM_PR_MAC_POLICY="03",
                         AXIOM_APPLE_REVIEW=gate.HOST_MERGE + ":" + head)
        current.update(head=dict(current["head"], sha=gate.OLD_HEAD),
                       base=dict(current["base"], sha=gate.CA_MERGE), merge_commit_sha=None,
                       mergeable=False, mergeable_state="dirty", changed_files=10)
        gate.apple_admission(current, head, variables)
        with self.assertRaises(ValueError):
            gate.apple_admission(dict(current, merge_commit_sha="bad"), head, variables)
        for change in (dict(mergeable=True), dict(mergeable_state="unknown"), dict(changed_files=8),
                       dict(base=dict(current["base"], sha=gate.HOST_MERGE))):
            with self.assertRaises(ValueError):
                gate.apple_admission(dict(current, **change), head, variables)
        missing = dict(current)
        del missing["merge_commit_sha"]
        with self.assertRaises(ValueError):
            gate.apple_admission(missing, head, variables)
        for change in (dict(AXIOM_APPLE_REVIEW=""), dict(AXIOM_APPLE_REVIEW="stale:" + head),
                       dict(AXIOM_PR_MAC_POLICY="02"), dict(AXIOM_APPLE_POOL="")):
            with self.assertRaises(ValueError):
                gate.apple_admission(current, head, dict(variables, **change))
        receipt = dict(self.run, id=500, head_sha=self.main, path=".github/workflows/mosapi-preflight.yml",
                       event="workflow_dispatch", head_branch="main", actor=user, triggering_actor=user,
                       created_at=now, updated_at=now)
        steps = [dict(name=label, conclusion="success") for label in (
            "Verify signed main control merge and its tested source", "Collect counts only and stop for reconciliation", "Recheck delivery journal and writers")]
        self.responses["actions/workflows/mosapi-preflight.yml/runs?head_sha=" + self.main + "&per_page=100"] = dict(
            total_count=1, workflow_runs=[receipt])
        self.responses["actions/runs/500/attempts/1/jobs?per_page=100"] = dict(total_count=1, jobs=[
            dict(name="inspect", conclusion="success", head_sha=self.main, run_id=500, run_attempt=1, steps=steps)])

        def source():
            return gate.evidence(self.main, self.merge, 42, self.version)

        self.assertEqual(source()[0], policy)
        self.run.update(workflow_id=464187055, path=".github/workflows/pr-gate.yml")
        gate.query_source(self.main)
        for obj, change in [(candidate_child, dict(head_sha=gate.HOST_MERGE)),
                            (candidate_worker, dict(runner_id=490)), (candidate_child, dict(run_attempt=2)),
                            (self.run, dict(display_title=self.run["display_title"].replace("review", "hosted"))),
                            (ca_run, dict(run_attempt=2)), (ca_run, dict(run_number=347)),
                            (plan, dict(digest="bad")), (plan, dict(expired=True)),
                            (ca_jobs["jobs"][3], dict(id=1)), (ca_jobs["jobs"][8], dict(conclusion="skipped")),
                            (child, dict(head_sha=gate.DECISION_MERGE)),
                            (self.responses["git/commits/" + gate.CA_MERGE]["verification"], dict(verified=False)),
                            (decision_run, dict(run_attempt=2)), (decision_run, dict(run_number=345)),
                            (decision_jobs["jobs"][2], dict(id=1)), (child, dict(head_sha=gate.DETAIL_MERGE)),
                            (self.responses["git/commits/" + gate.DECISION_MERGE]["verification"], dict(verified=False)),
                            (detail_run, dict(run_attempt=2)), (detail_run, dict(run_number=344)),
                            (detail_jobs["jobs"][2], dict(id=1)), (child, dict(head_sha=gate.ROUTE_MERGE)),
                            (self.responses["git/commits/" + gate.DETAIL_MERGE]["verification"], dict(verified=False)),
                            (route_run, dict(run_attempt=2)), (route_run, dict(run_number=344)),
                            (route_jobs["jobs"][2], dict(id=1)), (route_jobs["jobs"][1], dict(conclusion="failure")),
                            (self.responses["git/commits/" + gate.OLD_HEAD]["tree"], dict(sha="bad")),
                            (sync, dict(parents=sync["parents"][::-1])), (sync["tree"], dict(sha="bad")),
                            (self.responses["git/commits/" + "7"*40], dict(parents=sync["parents"])),
                            (self.responses["git/commits/" + gate.ROUTE_MERGE]["verification"], dict(verified=False)),
                            (worker, dict(head_sha=gate.DECISION_MERGE)), (worker, dict(runner_id=490)), (worker, dict(runner_group_id=3)),
                            (child, dict(run_attempt=2)), (parent, dict(run_attempt=2)),
                            (parent, dict(display_title=parent["display_title"].replace("review", "hosted")))]:
            with patch.dict(obj, change), self.assertRaises(ValueError):
                source()
        with patch.dict(self.responses, {"deployments?environment=sdk-mosapi-v2.12.1&per_page=1": [{}]}), self.assertRaises(ValueError):
            source()
        with patch.dict(receipt, created_at=self.pr["merged_at"], updated_at=self.pr["merged_at"]):
            with self.assertRaises(ValueError):
                source()
            gate.require_cms_check(self.main, self.pr["merged_at"], int(gate.utc(self.pr["merged_at"]).timestamp()))

        with patch.dict(self.responses, {f"commits/{policy}/pulls": [dict(number=800)]}), self.assertRaises(ValueError):
            source()
        for obj, values in [(deliveries["workflow_runs"][0], dict(status="queued")), (receipt, dict(head_sha=policy)), (receipt, dict(run_attempt=2)),
                            (steps[1], dict(conclusion="skipped")), (receipt, dict(conclusion="failure"))]:
            with patch.dict(obj, values), self.assertRaises(ValueError):
                source()
        with patch.dict(self.pr["head"], ref="release-review/v2.12.1"), self.assertRaises(ValueError):
            source()
        with patch.dict(self.responses["git/commits/" + policy]["verification"], verified=False), self.assertRaises(ValueError):
            source()
        with patch.dict(self.responses["actions/runs/124/attempts/1/jobs?per_page=100"], jobs=[]), self.assertRaises(ValueError):
            source()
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
        for n in (52730875175, 52730897578):
            with patch.dict(self.responses[f"actions/runs/{n}/attempts/1"], conclusion="success"), self.assertRaises(ValueError):
                source()
        for sha in (gate.PERF_MERGE, gate.PERF_TESTED, gate.SCHED_MERGE, gate.ROTATION_MERGE, gate.HOST_MERGE):
            with patch.dict(self.responses["git/commits/" + sha]["tree"], sha="wrong"), self.assertRaises(ValueError):
                source()
        for artifact, _, _ in gate.NEW_PLANS.values():
            with patch.dict(self.responses[f"actions/artifacts/{artifact}"], expired=True), self.assertRaises(ValueError):
                source()
        for n in (312, 315, 318, 319, 320, 321, 323, 322, 324, 325, 317, 18):
            with patch.dict(self.responses, {f"pulls/{n}/reviews?per_page=100":
                                             [dict(self.review, state="CHANGES_REQUESTED")]}), self.assertRaises(ValueError):
                source()
        for obj, change in [(item, dict(value=encode(dict(record, review="ctx_aaaaaaaaaaaa")))),
                            (item, dict(updated_at="2025-12-02T11:01:00Z")),
                            (run, dict(run_attempt=2)), (self.responses["pulls/317"]["head"], dict(ref="other")),
                            (self.responses["git/commits/" + "8"*40]["tree"], dict(sha="bad")),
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
             patch.object(planner, "routing_changes", return_value=set()), \
             patch.object(planner, "server_checks_only", return_value=set()):
            result = planner.plan("base", "head")
        self.assertEqual(set(result["selected"]), planner.classify(paths))
        self.assertNotIn("identity", result["selected"])

    def test_rotation_requires_all_version_checks(self):
        from tools.ci import classify as planner
        with patch.object(planner, "find_merge_base", return_value="base"), \
             patch.object(planner, "diff_paths", return_value=gate.ROTATION), \
             patch.object(planner, "routing_changes", return_value=set()), \
             patch.object(planner, "server_checks_only", return_value=set()):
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
        with patch.dict(self.pr, merged=False, state="open", mergeable=True, mergeable_state="clean", merge_commit_sha=self.merge), \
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

    def test_empty_review_requires_live_admin_without_legacy_comment(self):
        number = 801
        admin = self.user
        self.pr.update(number=number, merged_by=admin, user=dict(id=45, type="User"))
        self.review["submitted_at"] = self.run["updated_at"]
        self.run["display_title"] = self.run["display_title"].replace("#278", "#801")
        self.responses.update({
            "pulls/801": self.pr, "pulls/801/reviews?per_page=100": self.reviews,
            "git/commits/" + self.head: dict(tree=dict(sha="e"*40)),
            "git/matching-refs/tags/v2.10.12": [], "git/matching-refs/heads/v2.10.12": [],
            "releases?per_page=100": [], "actions/runs?branch=v2.10.12": dict(total_count=0)})
        with patch.dict(self.pr, merged=False, state="open", mergeable=True, mergeable_state="clean", merge_commit_sha=self.merge), \
             patch.dict(self.responses, {"branches/main": dict(commit=dict(sha=self.base))}):
            gate.before_merge("review-check", number, "luckievan")
            with patch.dict(self.pr, mergeable_state="blocked"), self.assertRaises(ValueError):
                gate.before_merge("review-check", number, "luckievan")
            with patch.dict(self.responses, {"git/matching-refs/tags/v2.10.12": [{}]}), self.assertRaises(ValueError):
                gate.before_merge("review-check", number, "luckievan")
        self.check()
        with patch.dict(self.permission, permission="write"), self.assertRaises(ValueError):
            self.check()
        self.reviews.append(dict(self.review, state="CHANGES_REQUESTED"))
        with self.assertRaises(ValueError):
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


class HostedMacCore(unittest.TestCase):
    def test_lock_transport_and_failure_cleanup(self):
        import os
        import subprocess
        import tempfile
        from tools import bootstrap_deps as deps

        lock = json.loads(deps.LOCK_PATH.read_text())
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.enterContext(patch.object(deps, "DEPS", root))
        self.enterContext(patch.dict(os.environ, dict(AXIOM_PR_APPLE_BUILD="1", MAC_EXECUTION="single-sdk")))
        with patch.object(deps, "mac_pr_core") as fetch:
            deps.bootstrap_core(lock, False, False)
            self.assertEqual(fetch.call_count, 3)
            for call in fetch.call_args_list:
                directory, url, revision = call.args
                repo = url.removeprefix("https://github.com/").removesuffix(".git")
                self.assertIn((directory, repo, revision), deps.MAC_PR_ARCHIVES)

        def corrupt(args, **kwargs):
            self.assertEqual(args[:4], ["curl", "-q", "--proto", "=https"])
            self.assertIs(kwargs["stdin"], subprocess.DEVNULL)
            self.assertTrue(kwargs["check"])
            Path(args[args.index("--output") + 1]).write_bytes(b"wrong archive")

        with patch.object(deps.subprocess, "run", side_effect=corrupt) as run:
            with self.assertRaisesRegex(RuntimeError, "SHA-256"):
                deps.bootstrap_core(lock, False, False)
            self.assertEqual(list(root.iterdir()), [])
            run.side_effect = subprocess.CalledProcessError(22, "curl")
            with self.assertRaises(subprocess.CalledProcessError):
                deps.bootstrap_core(lock, False, False)
            self.assertEqual(list(root.iterdir()), [])
            for change in (dict(commit="0"*40), dict(url="https://example.org/google/googletest.git")):
                with patch.dict(lock["dependencies"]["googletest"], change), self.assertRaises(RuntimeError):
                    deps.bootstrap_core(lock, False, False)
            self.assertEqual(run.call_count, 2)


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
