import copy
import unittest
import json
from pathlib import Path
import tempfile
from unittest.mock import patch

from tools.release import registry_preflight, tag_admission, tag_snapshot
from tools.release.tests import test_tag_admission as _fixture_test_tag_admission


class TagSnapshot(unittest.TestCase):
    def setUp(self):
        fixture = _fixture_test_tag_admission.TagAdmission()
        fixture.setUp()
        self.fixture = fixture
        sha, head, base, tested = fixture.sha, "d" * 40, fixture.base, fixture.tested
        self.event = fixture.args["context"] | dict(actor="luckievan", actor_id=136231429, triggering_actor="luckievan", run_id=8, run_number=71,
            workflow_ref=tag_admission.REPOSITORY + "/.github/workflows/sdk-preview-release.yml@refs/tags/v3.1.0",
            workflow_sha=sha, control_sha=sha, control_ref=tag_admission.REPOSITORY + '/.github/workflows/tag-admission-shadow.yml@refs/heads/main')
        self.paths = {
            "collaborators/luckievan/permission": {"permission": "admin", "user":
                {"id": 136231429, "login": "luckievan", "type": "User"}},
            "actions/runs/8": dict(id=8, path=".github/workflows/sdk-preview-release.yml", event="push", head_sha=sha,
                run_attempt=1, run_number=71, repository={"id": tag_admission.REPOSITORY_ID},
                head_repository={"id": tag_admission.REPOSITORY_ID},
                actor={"login": "luckievan", "id": 136231429}, triggering_actor={"login": "luckievan", "id": 136231429}),
            "actions/workflows/sdk-preview-release.yml/runs?head_sha=" + sha + "&per_page=100":
                {"total_count": 1, "workflow_runs": [{"id": 8, "head_branch": "v3.1.0", "status": "in_progress"}]},
            "git/ref/tags/v3.1.0": {"object": {"type": "tag", "sha": "e" * 40}},
            "git/tags/" + "e" * 40: fixture.args["tag_object"],
            "branches/main": {"commit": {"sha": sha}},
            "commits/" + sha + "/pulls?per_page=100": [{"number": 18}],
            "pulls/18": {"number": 18, "head": {"sha": head}, "base": {"sha": base}},
            "actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + head + "&per_page=100":
                {"total_count": 1, "workflow_runs": [{"run_number": 1, "id": 17,
                    "display_title": f"verify #18 main {base} {tested} 6 linux"}]},
            "releases?per_page=100": [],
        }
        for name in tag_admission.FIXED_ENVIRONMENTS:
            self.paths["environments/" + name] = fixture.args["environment"] | {"name": name}
            self.paths["environments/" + name + "/deployment-branch-policies?per_page=100"] = (
                fixture.args["policies"] if name in ('axiom-release-publish', 'axiom-release-notify') else
                {"total_count": 1, "branch_policies":[{"name":"v*", "type":"tag"}]})

    def run_snapshot(self, event=None):
        def read(path):
            return copy.deepcopy(self.paths[path])
        with patch.object(registry_preflight, "coordinates_at", return_value=self.fixture.coordinates), \
                patch.object(tag_admission.version_release, "evidence", return_value=(self.fixture.base, self.fixture.pr)), \
                patch.object(tag_admission, "version_scope_verified", return_value=True):
            return tag_snapshot.collect(event=event or self.event, api=read,
                registry_check=lambda *_: self.fixture.args["package_status"])

    def test_empty_namespace_attestation_must_match_both_environment_variables(self):
        import os
        name='@mostorm/axiom-protocol'
        for env in ('axiom-release-preflight','axiom-release-publish'):
            self.paths['environments/'+env+'/variables/AXIOM_EMPTY_NAMESPACES']={
                'name':'AXIOM_EMPTY_NAMESPACES','value':name}
        with patch.dict(os.environ,{'AXIOM_EMPTY_NAMESPACES':name}):
            self.assertEqual(self.run_snapshot()['version'],'3.1.0')
            self.paths['environments/axiom-release-publish/variables/AXIOM_EMPTY_NAMESPACES']['value']=''
            with self.assertRaises(ValueError): self.run_snapshot()

    def test_enabled_mosapi_requires_a_fixed_main_only_environment(self):
        name = 'axiom-release-mosapi'
        self.paths['environments/'+name] = self.fixture.args['environment'] | {'name':name}
        path = 'environments/'+name+'/deployment-branch-policies?per_page=100'
        self.paths[path] = {'total_count':1,'branch_policies':[{'type':'branch','name':'main'}]}
        event = self.event | {'mosapi_enabled':True}
        self.assertEqual(self.run_snapshot(event)['version'],'3.1.0')
        self.paths[path]['branch_policies'][0]['name'] = '*'
        with self.assertRaises(ValueError): self.run_snapshot(event)
        # A disabled optional mirror imposes no additional environment dependency.
        del self.paths['environments/'+name]
        self.assertEqual(self.run_snapshot()['version'],'3.1.0')

    def test_complete_snapshot(self):
        self.assertEqual(self.run_snapshot()["checks"], 17)

    def test_later_attempt_must_match_live_run(self):
        event = self.event | {'attempt': 2}
        with self.assertRaises(ValueError):
            self.run_snapshot(event)
        self.paths['actions/runs/8']['run_attempt'] = 2
        self.assertEqual(self.run_snapshot(event)['sha'], self.fixture.sha)

    def test_metadata_run_does_not_replace_the_verified_pr_run(self):
        head = self.paths['pulls/18']['head']['sha']
        history = self.paths['actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=' + head + '&per_page=100']
        original = history['workflow_runs'][0]
        history['workflow_runs'].append(original | {'id': 18, 'run_number': 2,
            'display_title': original['display_title'].replace('verify', 'metadata', 1)})
        history['total_count'] = 2
        self.assertEqual(self.run_snapshot()['checks'], 17)

    def test_merged_ancestor_remains_eligible_after_main_advances(self):
        current = "f" * 40
        sha = self.fixture.sha
        self.paths["branches/main"] = {"commit": {"sha": current}}
        path = "compare/" + sha + "..." + current + "?per_page=1"
        self.paths[path] = {"status": "ahead", "base_commit": {"sha": sha}, "merge_base_commit": {"sha": sha}}
        self.assertEqual(self.run_snapshot()["sha"], sha)
        for field in ("status", "base_commit", "merge_base_commit"):
            saved = copy.deepcopy(self.paths[path])
            self.paths[path][field] = "diverged" if field == "status" else {"sha": "e"*40}
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.run_snapshot()
            self.paths[path] = saved

    def test_authorized_maintainer_can_retry_on_the_same_unchanged_tag(self):
        event = self.event | {"event": "workflow_dispatch", "actor": "alice", "actor_id": 555,
                              "triggering_actor": "alice", "dispatch_inputs": {
                                  'publish_release': 'true', 'reviewed_sha': self.fixture.sha,
                                  'web_formal': 'false', 'web_preview': 'off',
                                  'protocol_validate': 'false', 'protocol_publish': 'false',
                                  'browser_probe_only': 'false'}}
        user = {"id": 555, "login": "alice", "type": "User"}
        self.paths["collaborators/alice/permission"] = {"permission": "maintain", "user": user}
        self.paths["actions/runs/8"].update(event="workflow_dispatch", actor=user, triggering_actor=user)
        path = "actions/workflows/sdk-preview-release.yml/runs?head_sha=" + self.fixture.sha + "&per_page=100"
        self.paths[path] = {"total_count": 2, "workflow_runs": [
            {"id": 8, "head_branch": "v3.1.0", "status": "in_progress"},
            {"id": 9, "head_branch": "v3.1.0", "status": "completed"}]}
        self.assertEqual(self.run_snapshot(event)["checks"], 17)
        self.paths["collaborators/alice/permission"]["permission"] = "write"
        with self.assertRaises(ValueError):
            self.run_snapshot(event)

    def test_no_tag_policy_or_ref_protected_dependency(self):
        event = self.event | {'ref_protected': False}
        self.assertEqual(self.run_snapshot(event)['checks'], 17)
        self.assertNotIn('ref_protected', self.event)
        # The fixture API permits only the paths explicitly listed in self.paths.
        self.assertFalse(any('ruleset' in path for path in self.paths))
        root = Path(__file__).resolve().parents[3]
        shadow = (root / '.github/workflows/tag-admission-shadow.yml').read_text()
        condition = shadow.split('    runs-on:', 1)[0]
        self.assertNotIn('github.ref_protected', condition)
        wrapper = (root / '.github/workflows/sdk-preview-release.yml').read_text()
        condition = wrapper.split('  shadow-admission:', 1)[1].split('  sdk:', 1)[0]
        self.assertIn('github.ref_protected', condition)
        self.assertIn("contains(github.ref, '-rc.')", condition)
        sdk = wrapper.split('  sdk:', 1)[1].split('  preview-source:', 1)[0]
        self.assertIn('needs: shadow-admission', sdk)
        self.assertIn("needs.shadow-admission.result == 'success'", sdk)
        self.assertNotIn("vars.AXIOM_RELEASE_SHADOW", sdk)
        self.assertIn('!cancelled()', sdk)

    def test_untrusted_event_cannot_reach_api(self):
        event = self.event | {"event": "pull_request"}
        with self.assertRaises(ValueError):
            tag_snapshot.collect(event=event, api=lambda _: self.fail("unexpected API call"))

    def test_rejects_incomplete_or_forged_snapshots(self):
        for path, value in (("branches/main", {"commit": {"sha": "f" * 40}}),
                            ("commits/" + self.fixture.sha + "/pulls?per_page=100", []),
                            ("environments/axiom-release-producer", {}),
                            ("releases?per_page=100", [{}] * 100)):
            previous = self.paths[path]
            self.paths[path] = value
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.run_snapshot()
            self.paths[path] = previous

    def test_main_advance_is_allowed_but_divergence_or_tag_move_is_rejected(self):
        for scenario in ('advance', 'diverge', 'tag'):
            calls = {}
            def read(key):
                calls[key] = calls.get(key, 0) + 1
                if key.startswith('compare/'):
                    return {'status': 'ahead' if scenario == 'advance' else 'diverged',
                            'base_commit': {'sha': self.fixture.sha},
                            'merge_base_commit': {'sha': self.fixture.sha}}
                value = copy.deepcopy(self.paths[key])
                if key == 'branches/main' and calls[key] == 2 and scenario != 'tag':
                    value['commit']['sha'] = 'f'*40
                if key == 'git/ref/tags/v3.1.0' and calls[key] == 2 and scenario == 'tag':
                    value['object']['sha'] = 'f'*40
                return value
            with self.subTest(scenario=scenario), patch.object(registry_preflight, "coordinates_at", return_value=self.fixture.coordinates), \
                    patch.object(tag_admission.version_release, "evidence", return_value=(self.fixture.base, self.fixture.pr)), \
                    patch.object(tag_admission, "version_scope_verified", return_value=True):
                if scenario == 'advance':
                    result = tag_snapshot.collect(event=self.event, api=read,
                                                  registry_check=lambda *_: self.fixture.args["package_status"])
                    self.assertEqual(result['sha'], self.fixture.sha)
                else:
                    with self.assertRaises(ValueError):
                        tag_snapshot.collect(event=self.event, api=read,
                                             registry_check=lambda *_: self.fixture.args["package_status"])

    def test_duplicate_or_incomplete_tag_run_history_rejected(self):
        path = "actions/workflows/sdk-preview-release.yml/runs?head_sha=" + self.fixture.sha + "&per_page=100"
        for history in ({"total_count": 0, "workflow_runs": []},
                        {"total_count": 2, "workflow_runs": [{"id": 8, "head_branch": "v3.1.0", "status": "in_progress"}]},
                        {"total_count": 2, "workflow_runs": [{"id": 8, "head_branch": "v3.1.0", "status": "in_progress"},
                                                               {"id": 9, "head_branch": "v3.1.0", "status": "in_progress"}]},
                        {"total_count": 1, "workflow_runs": [{"id": 9, "head_branch": "v3.1.0", "status": "in_progress"}]}):
            self.paths[path] = history
            with self.subTest(history=history), self.assertRaises(ValueError):
                self.run_snapshot()
        self.paths[path] = {"total_count": 2, "workflow_runs": [{"id": 8, "head_branch": "v3.1.0", "status": "in_progress"},
                                                                 {"id": 9, "head_branch": "other"}]}
        self.assertEqual(self.run_snapshot()["checks"], 17)
        self.paths[path] = {"total_count": 2, "workflow_runs": [{"id": 8, "head_branch": "v3.1.0", "status": "in_progress"},
                                                                 {"id": 9, "head_branch": "v3.1.0", "status": "completed"}]}
        self.assertEqual(self.run_snapshot()["checks"], 17)

    def test_event_parser_and_shadow_boundary(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "event.json"
            path.write_text(json.dumps({"deleted": False, "forced": False}))
            env = {"GITHUB_EVENT_PATH": str(path), "GITHUB_REPOSITORY": tag_admission.REPOSITORY,
                   "GITHUB_REPOSITORY_ID": str(tag_admission.REPOSITORY_ID), "GITHUB_EVENT_NAME": "push",
                   "GITHUB_REF": self.event["ref"], "GITHUB_RUN_ATTEMPT": "1",
                   "GITHUB_SHA": self.fixture.sha, "GITHUB_ACTOR": "luckievan", "GITHUB_ACTOR_ID": "136231429", "GITHUB_TRIGGERING_ACTOR": "luckievan",
                   "GITHUB_RUN_ID": "8", "GITHUB_RUN_NUMBER": "71", "GITHUB_WORKFLOW_REF": self.event["workflow_ref"],
                   "GITHUB_WORKFLOW_SHA": self.fixture.sha, "CONTROL_SHA": self.event["control_sha"],
                   "CONTROL_REF": self.event["control_ref"]}
            self.assertEqual(tag_snapshot.event_from_environment(env), self.event)
            output = Path(directory) / "output"
            tag_snapshot.write_proof(self.event, {"sha": self.fixture.sha, "version": "3.1.0"}, output)
            proof = json.loads(output.read_text().removeprefix("read_only_proof="))
            self.assertEqual((proof["run"], proof["attempt"], proof["build"], proof["ref"]),
                             (8, 1, 71, "refs/tags/v3.1.0"))
        root = Path(__file__).resolve().parents[3]
        shadow = (root / ".github/workflows/tag-admission-shadow.yml").read_text()
        wrapper = (root / ".github/workflows/sdk-preview-release.yml").read_text()
        self.assertLess(shadow.index("Verify main control and candidate before checkout"), shadow.index("actions/checkout"))
        self.assertIn("secrets.AXIOM_NPM_TOKEN", shadow)
        self.assertNotIn("AXIOM_REGISTRY_READ_TOKEN", shadow)
        self.assertLess(shadow.index("Verify main control and candidate before checkout"), shadow.index("secrets.AXIOM_NPM_TOKEN"))
        self.assertEqual(shadow.count("secrets.AXIOM_NPM_TOKEN"), 1)
        self.assertNotIn("contents: write", shadow)
        self.assertIn("tag-admission-shadow.yml@main", wrapper)


if __name__ == "__main__":
    unittest.main()
