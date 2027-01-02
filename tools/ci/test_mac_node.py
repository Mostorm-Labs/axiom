"""CI-03 uses the reviewed archive, even on an isolated offline runner."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile
from threading import Barrier
import unittest
from unittest.mock import patch

from tools.ci import mac_node


class MacNode(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.cache = self.root / "seed"
        self.cache.mkdir()
        self.archive = self.cache / "node-v24.18.0-darwin-arm64.tar.gz"
        self.lock = json.loads((Path(__file__).resolve().parents[2] / "deps.lock.json").read_bytes())
        self.binary = b'#!/bin/sh\ntest "$1" = --version || exit 1\necho v24.18.0\n'
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w:gz") as package:
            entry = tarfile.TarInfo("node-v24.18.0-darwin-arm64/bin/node")
            entry.mode = 0o755
            entry.size = len(self.binary)
            package.addfile(entry, io.BytesIO(self.binary))
        self.data = stream.getvalue()
        info = self.lock["dependencies"]["node"]["archives"]["darwin-arm64"]
        info["sha256"] = hashlib.sha256(self.data).hexdigest()
        self.enterContext(patch.dict(os.environ, RUNNER_OS="macOS", RUNNER_ARCH="ARM64"))

    def test_verified_offline_archive_replaces_even_a_matching_version_marker(self):
        self.archive.write_bytes(self.data)
        node = self.root / "node"
        node.mkdir()
        (node / ".canvas-poc-version").write_text("24.18.0")
        self.assertEqual(mac_node.mac_node_seed(self.lock, self.cache, offline=True), self.data)
        with patch.object(subprocess, "Popen", wraps=subprocess.Popen) as child:
            mac_node.install(self.lock, self.cache, self.root)
            self.assertEqual([args.args[0][-1] for args in child.call_args_list], ["--version"])
        self.assertEqual((node / "bin/node").read_bytes(), self.binary)

    def test_wrong_executable_version_cannot_be_activated(self):
        self.archive.write_bytes(self.data)
        with patch.object(subprocess, "check_output", return_value="v22.0.0\n"), self.assertRaisesRegex(
                ValueError, "version does not match"):
            mac_node.install(self.lock, self.cache, self.root)
        self.assertFalse((self.root / "node").exists())

    @patch.object(subprocess, "run")
    def test_bad_or_interrupted_transfer_never_replaces_or_installs(self, curl):
        for old in (None, b"old"):
            if old:
                self.archive.write_bytes(old)
            curl.reset_mock()
            with self.assertRaises(ValueError):
                mac_node.mac_node_seed(self.lock, self.cache, offline=True)
            curl.assert_not_called()
            for error in (None, subprocess.TimeoutExpired("curl", 180), subprocess.CalledProcessError(28, "curl")):
                def interrupted(args, *, check, timeout):
                    self.assertEqual(timeout, 180)
                    Path(args[args.index("--output")+1]).write_bytes(b"partial")
                    if error:
                        raise error

                curl.side_effect = interrupted
                with self.assertRaises(type(error) if error else ValueError):
                    mac_node.install(self.lock, self.cache, self.root)
                self.assertEqual(list(self.cache.iterdir()), [self.archive] if old else [])
                if old:
                    self.assertEqual(self.archive.read_bytes(), old)
                self.assertFalse((self.root / "node").exists())
            self.assertEqual(curl.call_count, 3)

    @patch.object(subprocess, "run")
    def test_concurrent_cold_or_damaged_seed_has_one_atomic_verified_result(self, curl):
        barrier = Barrier(2, timeout=5)

        def transfer(args, *, check, timeout):
            self.assertTrue(check)
            self.assertEqual(args[:2], ["/usr/bin/curl", "-q"])
            self.assertEqual(args[-1], "https://nodejs.org/dist/v24.18.0/" + self.archive.name)
            for flag, value in (("--connect-timeout", "10"), ("--speed-limit", "65536"),
                                ("--speed-time", "20"), ("--max-time", "100"), ("--retry", "2"),
                                ("--retry-delay", "2"), ("--retry-max-time", "180")):
                self.assertEqual(args[args.index(flag)+1], value)
            # One subprocess deadline covers all three attempts and both delays.
            self.assertEqual(timeout, 180)
            path = Path(args[args.index("--output")+1])
            self.assertEqual(path.parent.parent, self.cache)
            path.write_bytes(b"partial")
            barrier.wait()
            self.assertTrue(not self.archive.exists() or self.archive.read_bytes() in (b"bad", self.data))
            path.write_bytes(self.data)

        curl.side_effect = transfer
        for damaged in (False, True):
            if damaged:
                self.archive.write_bytes(b"bad")
            with ThreadPoolExecutor(2) as pool:
                futures = [pool.submit(mac_node.mac_node_seed, self.lock, self.cache) for _ in range(2)]
                self.assertEqual([f.result() for f in futures], [self.data, self.data])
            self.assertEqual(self.archive.read_bytes(), self.data)
            self.assertEqual(list(self.cache.iterdir()), [self.archive])
        self.assertEqual(curl.call_count, 4)

    @patch.object(subprocess, "run")
    def test_unsafe_cache_and_wrong_platform_fail_before_network(self, curl):
        link = self.root / "alias"
        link.symlink_to(self.cache, target_is_directory=True)
        with self.assertRaises(ValueError):
            mac_node.mac_node_seed(self.lock, link)
        with patch.dict(os.environ, RUNNER_ARCH="X64"), self.assertRaises(ValueError):
            mac_node.install(self.lock, self.cache, self.root)
        curl.assert_not_called()
