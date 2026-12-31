import copy
import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from tools.release import artifact_inventory, producer_evidence, shadow_bundle
from tools.release.tests import test_consumer_package as _fixture_consumer
from tools.release.tests.test_consumer_package import ( REPO, REVISION,
                                                        rn_package_fixtures, web_windows_archives)


class ShadowBundle(unittest.TestCase):
    def test_real_package_fixtures_and_failure_paths(self):
        version = json.loads((REPO / "sdk/version.json").read_text())["version"]
        event = {"run_id": 42, "run_number": 71, "attempt": 1}
        jobs = [dict(id=index, name=name, run_id=42, run_attempt=1, head_sha=REVISION,
                     status="completed", conclusion="success",
                     runner_id=producer_evidence.FIXED_RUNNERS.get(name, (index, '', ''))[0],
                     runner_name=producer_evidence.FIXED_RUNNERS.get(name, (index, '', ''))[1],
                     runner_group_name=producer_evidence.FIXED_RUNNERS.get(name, (index, '', ''))[2],
                     runner_group_id=1, labels=['self-hosted','macOS','ARM64','mac-ci-arm64-03'],
                     steps=[dict(name=step, status="completed", conclusion="success", number=number)
                            for number, step in enumerate(producer_evidence.ORDER[name], 1)])
                for index, (name, steps) in enumerate(producer_evidence.REQUIRED.items(), 1)]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            rn_package_fixtures(root / "packages", version, 71)
            result = _fixture_consumer.ConsumerPayloadTest().package_native(root)
            self.assertEqual(result.returncode, 0, result.stderr)
            web_windows_archives(root, root / "release", version, 71)
            files = {}
            artifacts, receipts = [], []
            for index, path in enumerate(sorted((root / "release").glob("*.zip")), 1):
                buffer = io.BytesIO()
                with zipfile.ZipFile(buffer, "w") as outer:
                    outer.writestr(path.name, path.read_bytes())
                files[index] = buffer.getvalue()
                digest = "sha256:" + hashlib.sha256(files[index]).hexdigest()
                artifacts.append(dict(id=index, name=path.name, expired=False, digest=digest,
                    workflow_run=dict(id=42, head_sha=REVISION, repository_id=artifact_inventory.REPOSITORY_ID,
                                      head_repository_id=artifact_inventory.REPOSITORY_ID)))
                receipts.append(dict(name=path.name, artifact_id=index, run_id=42, attempt=1,
                                     revision=REVISION, version=version, digest=digest))
            args = dict(event=event, api=lambda _: None, registry_check=lambda *_: None, jobs=jobs,
                        total_jobs=len(jobs), artifacts=artifacts, receipts=receipts, read=lambda key: files[key])
            with patch.object(shadow_bundle.tag_snapshot, "collect", return_value={"sha": REVISION, "version": version}):
                self.assertFalse(shadow_bundle.verify(**args)["publish_authorized"])
                bad = copy.deepcopy(jobs)
                bad[0]["conclusion"] = "failure"
                with self.assertRaises(ValueError):
                    shadow_bundle.verify(**(args | {"jobs": bad}))
                with self.assertRaises(ValueError):
                    shadow_bundle.verify(**(args | {"receipts": receipts[:-1]}))
                with self.assertRaises(ValueError):
                    shadow_bundle.verify(**(args | {"read": lambda _: b"forged"}))


if __name__ == "__main__":
    unittest.main()
