from pathlib import Path
import threading
import unittest
from unittest.mock import patch

from tools.release import parallel_native as producer


class ParallelNative(unittest.TestCase):
    def simulate(self, failure=None, changed=False):
        barrier = threading.Barrier(2, timeout=5)
        completed = set()
        receipts = []

        def build(family, targets):
            barrier.wait()
            if family == failure:
                raise ValueError("build failed")
            completed.update(targets)

        def stage(platform, repo, revision):
            self.assertEqual(completed, {"macos-arm64", "ios-arm64", "ios-simulator-arm64",
                                         "android-arm64-v8a", "android-x86_64"})
            receipts.append(platform)

        with patch.object(producer.native, "source_identity", return_value=("revision", False)), \
                patch.object(producer.subprocess, "check_output", side_effect=[b"a", b"b" if changed else b"a"]), \
                patch.object(producer, "compile_family", build), patch.object(producer, "stage", stage):
            if failure or changed:
                with self.assertRaisesRegex(ValueError, "tree changed" if changed else "build failed"):
                    producer.produce(Path.cwd(), "revision")
                self.assertEqual(receipts, [])
            else:
                producer.produce(Path.cwd(), "revision")
                self.assertEqual(receipts, ["android", "macos", "ios"])

    def test_join(self):
        self.simulate()

    def test_failure_from_either_branch_or_stale_tree_blocks_staging(self):
        self.simulate("apple")
        self.simulate("android")
        self.simulate(changed=True)

    def test_no_signing_or_upload_environment(self):
        with patch.dict(producer.os.environ, {"ANDROID_NDK_HOME": "/ndk", "SECRET": "fake"}), \
                patch.object(producer.subprocess, "run") as run:
            producer.compile_family("android", producer.FAMILIES["android"])
            self.assertEqual(run.call_count, 2)
            for call in run.call_args_list:
                self.assertNotIn("SECRET", call.kwargs["env"])
                self.assertTrue(call.kwargs["check"])
