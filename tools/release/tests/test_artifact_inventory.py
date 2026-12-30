import copy
import hashlib
import unittest

from tools.release import artifact_inventory as inventory


class ArtifactInventory(unittest.TestCase):
    def setUp(self):
        sha, digest = "a" * 40, "sha256:" + hashlib.sha256(b"archive").hexdigest()
        self.args = dict(run_id=42, attempt=1, revision=sha, version="3.1.0", expected={"web"},
                         artifacts=[dict(name="web", id=99, digest=digest, expired=False,
                                         workflow_run=dict(id=42, head_sha=sha,
                                                           repository_id=inventory.REPOSITORY_ID,
                                                           head_repository_id=inventory.REPOSITORY_ID))],
                         receipts=[dict(name="web", artifact_id=99, run_id=42, attempt=1,
                                        revision=sha, version="3.1.0", digest=digest)],
                         read=lambda artifact_id: b"archive")

    def test_exact_bytes_and_provenance(self):
        self.assertEqual(inventory.verify(**self.args), {"web": self.args["artifacts"][0]["digest"]})

    def test_rejects_missing_duplicate_and_wrong_scope(self):
        for field, value in (("run_id", 43), ("attempt", 2), ("revision", "b" * 40),
                             ("version", "3.1.1"), ("expected", {"web", "apple"}),
                             ("artifacts", []), ("receipts", []), ("read", lambda _: b"modified")):
            args = copy.deepcopy(self.args)
            args[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                inventory.verify(**args)
        for field, value in (("expired", True), ("id", 0), ("digest", "sha256:bad")):
            args = copy.deepcopy(self.args)
            args["artifacts"][0][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                inventory.verify(**args)
        for field, value in (("attempt", 2), ("artifact_id", 100), ("revision", "b" * 40)):
            args = copy.deepcopy(self.args)
            args["receipts"][0][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                inventory.verify(**args)


if __name__ == "__main__":
    unittest.main()
