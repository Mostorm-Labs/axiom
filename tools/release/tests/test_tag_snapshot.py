import copy
import unittest
from unittest.mock import patch

from tools.release import registry_preflight, tag_admission, tag_snapshot
from tools.release.tests.test_tag_admission import TagAdmission


class TagSnapshot(unittest.TestCase):
    def setUp(self):
        fixture = TagAdmission()
        fixture.setUp()
        self.fixture = fixture
        sha, head, base, tested = fixture.sha, "d" * 40, fixture.base, fixture.tested
        self.event = fixture.args["context"] | dict(actor="luckievan", triggering_actor="luckievan", run_id=8,
            workflow_ref=tag_admission.REPOSITORY + "/.github/workflows/sdk-preview-release.yml@refs/tags/v3.1.0",
            workflow_sha=sha)
        self.paths = {
            "collaborators/luckievan/permission": {"permission": "admin", "user":
                {"id": 136231429, "login": "luckievan", "type": "User"}},
            "actions/runs/8": dict(id=8, path=".github/workflows/sdk-preview-release.yml", event="push", head_sha=sha,
                run_attempt=1, repository={"id": tag_admission.REPOSITORY_ID},
                head_repository={"id": tag_admission.REPOSITORY_ID},
                actor={"login": "luckievan"}, triggering_actor={"login": "luckievan"}),
            "git/ref/tags/v3.1.0": {"object": {"type": "tag", "sha": "e" * 40}},
            "git/tags/" + "e" * 40: fixture.args["tag_object"],
            "branches/main": {"commit": {"sha": sha}},
            "commits/" + sha + "/pulls": [{"number": 18}],
            "pulls/18": {"number": 18, "head": {"sha": head}, "base": {"sha": base}},
            "actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + head + "&per_page=100":
                {"total_count": 1, "workflow_runs": [{"run_number": 1, "id": 17,
                    "display_title": f"verify #18 main {base} {tested} 6 linux"}]},
            "rulesets?includes_parents=false&per_page=100": [{"id": 3}],
            "rulesets/3": fixture.args["rulesets"][0],
            "environments/axiom-release": fixture.args["environment"],
            "environments/axiom-release/deployment-branch-policies?per_page=100": fixture.args["policies"],
            "releases?per_page=100": [],
        }

    def run_snapshot(self, event=None):
        def read(path):
            return copy.deepcopy(self.paths[path])
        with patch.object(registry_preflight, "coordinates", return_value=self.fixture.coordinates):
            return tag_snapshot.collect(event=event or self.event, api=read,
                evidence=lambda *_: (self.fixture.base, self.fixture.pr),
                registry_check=lambda *_: self.fixture.args["package_status"])

    def test_complete_snapshot(self):
        self.assertEqual(self.run_snapshot()["checks"], 17)

    def test_untrusted_event_cannot_reach_api(self):
        event = self.event | {"event": "pull_request"}
        with self.assertRaises(ValueError):
            tag_snapshot.collect(event=event, api=lambda _: self.fail("unexpected API call"))

    def test_rejects_incomplete_or_forged_snapshots(self):
        for path, value in (("branches/main", {"commit": {"sha": "f" * 40}}),
                            ("commits/" + self.fixture.sha + "/pulls", []),
                            ("rulesets?includes_parents=false&per_page=100", [{}] * 100),
                            ("environments/axiom-release", {}),
                            ("releases?per_page=100", [{}] * 100)):
            previous = self.paths[path]
            self.paths[path] = value
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.run_snapshot()
            self.paths[path] = previous


if __name__ == "__main__":
    unittest.main()
