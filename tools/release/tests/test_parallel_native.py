from pathlib import Path
import threading
import tempfile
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

    def test_split_unsigned_then_proof_bound_staging(self):
        identity = dict(run="42", attempt=1, revision="a" * 40, ref="refs/tags/v3.1.0",
                        build=71, version="3.1.0", tree="b" * 40)
        installs = {"fixture": "c" * 64}
        with tempfile.TemporaryDirectory() as directory, \
                patch.object(producer, "split_identity", return_value=identity), \
                patch.object(producer, "compile_family") as compile_family, \
                patch.object(producer, "install_digests", return_value=installs), \
                patch.object(producer, "stage") as stage:
            producer.compile_only(directory, identity["revision"], {})
            self.assertEqual(compile_family.call_count, 2)
            self.assertEqual(stage.call_count, 0)
            with self.assertRaises(ValueError):
                producer.stage_compiled(directory, identity["revision"], "bad", {})
            proof = "common:42:1:" + identity["revision"] + ":" + identity["ref"]
            producer.stage_compiled(directory, identity["revision"], proof, {})
            self.assertEqual([call.args[0] for call in stage.call_args_list], ["android", "macos", "ios"])
            marker = Path(directory) / "out/native-unsigned-compilation.json"
            marker.write_text('{"source":{}}')
            stage.reset_mock()
            with self.assertRaises(ValueError):
                producer.stage_compiled(directory, identity["revision"], proof, {})
            stage.assert_not_called()

    def test_install_snapshot_catches_apple_byte_changes(self):
        with tempfile.TemporaryDirectory() as directory, patch.object(producer.native, "validate_install"):
            repo = Path(directory)
            for targets in producer.FAMILIES.values():
                for target in targets:
                    install = repo / "out" / ("install-" + target)
                    install.mkdir(parents=True)
                    (install / "native-manifest.json").write_text("{}")
                    (install / "binary").write_bytes(b"original")
            identity = {"version": "3.1.0", "revision": "a" * 40}
            before = producer.install_digests(repo, identity)
            (repo / "out/install-macos-arm64/binary").write_bytes(b"modified")
            after = producer.install_digests(repo, identity)
            self.assertNotEqual(before["macos-arm64"], after["macos-arm64"])
            self.assertEqual(before["ios-arm64"], after["ios-arm64"])
