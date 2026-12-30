import copy
import unittest
from unittest.mock import patch

from tools.release import registry_preflight, tag_admission


class TagAdmission(unittest.TestCase):
    def setUp(self):
        self.sha, self.tested, self.base = "a" * 40, "b" * 40, "c" * 40
        self.pr = {"merged": True, "merge_commit_sha": self.sha, "base": {"ref": "main"}, "head": {"sha": "d" * 40}}
        self.coordinates = {registry_preflight.WEB: "3.1.0", registry_preflight.PROTOCOL: "3.1.0"}
        self.args = dict(
            context=dict(repository=tag_admission.REPOSITORY, repository_id=tag_admission.REPOSITORY_ID,
                         event="push", ref="refs/tags/v3.1.0", ref_protected=True, attempt=1,
                         sha=self.sha, deleted=False, forced=False),
            tag_object={"tag": "v3.1.0", "object": {"type": "commit", "sha": self.sha}},
            main_sha=self.sha, version="3.1.0", tested=self.tested, checks=17,
            environment={"name": tag_admission.ENVIRONMENT, "can_admins_bypass": False,
                         "deployment_branch_policy": {"protected_branches": False, "custom_branch_policies": True},
                         "protection_rules": [{"type": "branch_policy"}]},
            policies={"total_count": 1, "branch_policies": [{"type": "tag", "name": "v*"}]},
            rulesets=[{"target": "tag", "enforcement": "active", "source_type": "Repository",
                       "source": tag_admission.REPOSITORY, "bypass_actors": [],
                       "conditions": {"ref_name": {"include": ["refs/tags/v*"], "exclude": []}},
                       "rules": [{"type": "update"}, {"type": "deletion"}]}],
            releases=[], package_status={key + "@" + value: "available" for key, value in self.coordinates.items()})

    def admit(self, args=None):
        with patch.object(registry_preflight, "coordinates", return_value=self.coordinates), \
                patch.object(tag_admission.version_pr, "evidence", return_value=(self.base, self.pr)), \
                patch.object(tag_admission, "version_scope_verified", return_value=True):
            return tag_admission.admit(**(args or self.args))

    def test_success_uses_exact_version_pr_evidence(self):
        with patch.object(registry_preflight, "coordinates", return_value=self.coordinates), \
                patch.object(tag_admission.version_pr, "evidence", return_value=(self.base, self.pr)) as evidence, \
                patch.object(tag_admission, "version_scope_verified", return_value=True):
            self.assertEqual(tag_admission.admit(**self.args)["sha"], self.sha)
            evidence.assert_called_once_with(self.sha, self.tested, 17, "3.1.0")

    def test_rejects_untrusted_invocations_and_identity(self):
        for key, value in (("event", "workflow_dispatch"), ("ref", "refs/heads/main"),
                           ("ref_protected", False), ("repository_id", 1), ("attempt", 2), ("attempt", True),
                           ("deleted", True), ("forced", True), ("sha", "d" * 40)):
            args = copy.deepcopy(self.args)
            args["context"][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.admit(args)
        for key, value in (("version", "3.1.1"), ("main_sha", "d" * 40),
                           ("tested", "bad"), ("checks", 0), ("tag_object", {})):
            args = copy.deepcopy(self.args)
            args[key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.admit(args)

    def test_missing_or_weak_guards_fail_closed(self):
        variants = []
        for key, value in (("rulesets", []), ("policies", {}), ("environment", {}),
                           ("package_status", {}), ("releases", [{"draft": False, "tag_name": "v3.1.0"}]),
                           ("releases", [{"draft": True, "tag_name": "v2.0.0"}])):
            args = copy.deepcopy(self.args)
            args[key] = value
            variants.append(args)
        for field, value in (("bypass_actors", [{"actor_id": 1}]), ("enforcement", "disabled"),
                             ("rules", [{"type": "deletion"}])):
            args = copy.deepcopy(self.args)
            args["rulesets"][0][field] = value
            variants.append(args)
        args = copy.deepcopy(self.args)
        args["environment"]["can_admins_bypass"] = True
        variants.append(args)
        args = copy.deepcopy(self.args)
        args["package_status"][registry_preflight.WEB + "@3.1.0"] = "occupied"
        variants.append(args)
        for args in variants:
            with self.subTest(args=args), self.assertRaises(ValueError):
                self.admit(args)

    def test_pr_verifier_failure_and_unrelated_merge_rejected(self):
        def reject(*_):
            raise ValueError("PR verification failed")
        with patch.object(registry_preflight, "coordinates", return_value=self.coordinates):
            with patch.object(tag_admission.version_pr, "evidence", side_effect=reject), self.assertRaises(ValueError):
                tag_admission.admit(**self.args)
            with patch.object(tag_admission.version_pr, "evidence", return_value=(self.base, {**self.pr, "merge_commit_sha": "d" * 40})), self.assertRaises(ValueError):
                tag_admission.admit(**self.args)

    def test_rejects_mixed_version_source(self):
        with patch.object(registry_preflight, "coordinates", return_value=self.coordinates), \
                patch.object(tag_admission.version_pr, "evidence", return_value=(self.base, self.pr)), \
                patch.object(tag_admission, "version_scope_verified", return_value=False), self.assertRaises(ValueError):
            tag_admission.admit(**self.args)

    def test_version_scope_uses_complete_nul_delimited_diff(self):
        with patch.object(tag_admission.subprocess, "check_output", return_value=b"sdk/version.json\0"), \
                patch.object(tag_admission.version_scope, "synchronized", return_value=True) as scope:
            self.assertTrue(tag_admission.version_scope_verified(self.base, "d" * 40))
            scope.assert_called_once_with(["sdk/version.json"], self.base, "d" * 40)
        for raw in (b"", b"sdk/version.json", b"sdk/version.json\0sdk/version.json\0"):
            with patch.object(tag_admission.subprocess, "check_output", return_value=raw):
                self.assertFalse(tag_admission.version_scope_verified(self.base, "d" * 40))


if __name__ == "__main__":
    unittest.main()
