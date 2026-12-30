import copy
import unittest

from tools.release import parallel_policy as policy


class ParallelPolicy(unittest.TestCase):
    def setUp(self):
        self.identity = dict(repository_id=1306396623, event="push", actor="alice", actor_id=555, authorized=True,
                             triggering_actor="alice", attempt=1, run=42, build=250, sha="a" * 40,
                             main_contains_sha=True, tag_sha="a" * 40, ref="refs/tags/v3.1.0", version="3.1.0")
        names = set(policy.PUBLICATION) | {"admission", "windows_unsigned", "windows_signing_capacity"} | {
            name + "_capacity" for name in policy.BUILD}
        self.facts = {name: dict(result="success", run=42, attempt=1, sha="a" * 40,
                                 ref="refs/tags/v3.1.0", build=250) for name in names}

    def test_parallel_builds_and_serial_signing(self):
        facts = {key: value for key, value in self.facts.items() if key == "admission" or key.endswith("_capacity")}
        self.assertTrue(policy.ready("regression", self.identity, facts))
        for role, runner in policy.HOSTS.items():
            self.assertTrue(policy.ready(role, self.identity, facts, runner=runner))
            self.assertFalse(policy.ready(role, self.identity, facts, runner="other"))
        self.assertFalse(policy.ready("windows_sign", self.identity, facts, runner="windows-ci-01"))
        self.assertTrue(policy.ready("windows_sign", self.identity, self.facts, runner="windows-ci-01"))
        self.assertTrue(policy.ready("publish", self.identity, self.facts))

    def test_failure_cancellation_and_cross_run_block_signing_and_publishing(self):
        for name in policy.PUBLICATION:
            for field, value in (("result", "failure"), ("result", "cancelled"), ("run", 43),
                                 ("attempt", 2), ("attempt", True), ("sha", "b" * 40), ("build", 251)):
                facts = copy.deepcopy(self.facts)
                facts[name][field] = value
                self.assertFalse(policy.ready("publish", self.identity, facts))
                if name in ("regression", "windows_unsigned"):
                    self.assertFalse(policy.ready("windows_sign", self.identity, facts, runner="windows-ci-01"))
                self.assertTrue(policy.ready("windows_cleanup", self.identity, facts))

    def test_untrusted_event_or_wrong_tag_rejected(self):
        for field, value in (("event", "pull_request"), ("attempt", 2),
                             ("sha", "b" * 40), ("version", "3.1.1"), ("actor", ""), ("triggering_actor", ""),
                             ("authorized", False), ("main_contains_sha", False)):
            identity = self.identity | {field: value}
            self.assertFalse(policy.ready("web", identity, self.facts, runner="ubuntu-24.04"))
            self.assertFalse(policy.ready("publish", identity, self.facts))

    def test_complete_later_attempt_works_but_mixed_attempts_fail(self):
        identity = self.identity | {'attempt': 2}
        facts = {name: fact | {'attempt': 2} for name, fact in self.facts.items()}
        self.assertTrue(policy.ready('publish', identity, facts))
        facts['regression']['attempt'] = 1
        self.assertFalse(policy.ready('publish', identity, facts))


if __name__ == "__main__":
    unittest.main()
