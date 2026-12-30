import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.release import package_inventory
from tools.release.tests import test_consumer_package as _fixture_consumer
from tools.release.tests.test_consumer_package import ( REPO, REVISION,
                                                        rn_package_fixtures, web_windows_archives)


class PackageInventory(unittest.TestCase):
    def test_real_packaging_fixture_and_tampering(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            release = root / "release"
            version = json.loads((REPO / "sdk/version.json").read_text())["version"]
            rn_package_fixtures(root / "packages", version, 71)
            result = _fixture_consumer.ConsumerPayloadTest().package_native(root)
            self.assertEqual(result.returncode, 0, result.stderr)
            web_windows_archives(root, release, version, 71)
            digests = {path.name: hashlib.sha256(path.read_bytes()).hexdigest() for path in release.glob("*.zip")}
            package_inventory.verify(release, digests, REVISION, version, 71)
            self.assertTrue((release / "release.json").is_file())
            with self.assertRaises(ValueError):
                package_inventory.verify(release, digests, REVISION, version, 71)
            (release / "release.json").unlink()
            (release / "SHA256SUMS").unlink()
            with self.assertRaises(ValueError):
                package_inventory.verify(release, digests, "e" * 40, version, 71)
            with self.assertRaises(ValueError):
                package_inventory.verify(release, digests, REVISION, version, 72)
            target = release / "axiom-sdk-js.zip"
            target.write_bytes(target.read_bytes() + b"tamper")
            with self.assertRaises(ValueError):
                package_inventory.verify(release, digests, REVISION, version, 71)
            digests.pop("axiom-sdk-js.zip")
            with self.assertRaises(ValueError):
                package_inventory.verify(release, digests, REVISION, version, 71)


if __name__ == "__main__":
    unittest.main()
