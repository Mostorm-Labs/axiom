"""CI-03 uses the reviewed archive, even on an isolated offline runner."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import json
from pathlib import Path
import subprocess
import tarfile
import tempfile
from threading import Barrier
import unittest
from unittest.mock import patch

from tools import bootstrap_deps as deps


class MacNode(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.cache = self.root / "seed"
        self.cache.mkdir()
        self.archive = self.cache / "node-v24.18.0-darwin-arm64.tar.gz"
        self.lock = json.loads(deps.LOCK_PATH.read_bytes())
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w:gz") as package:
            entry = tarfile.TarInfo("node/bin/node")
            entry.size = 4
            package.addfile(entry, io.BytesIO(b"good"))
        self.data = stream.getvalue()
        info = self.lock["dependencies"]["node"]["archives"]["darwin-arm64"]
        info["sha256"] = hashlib.sha256(self.data).hexdigest()
        for prop, value in (("system", "Darwin"), ("machine", "arm64")):
            self.enterContext(patch.object(deps.platform, prop, return_value=value))
        self.enterContext(patch.object(deps, "DEPS", self.root))
        self.enterContext(patch.object(deps, "download", side_effect=AssertionError("unbounded fallback")))
        self.curl = self.enterContext(patch.object(subprocess, "run", side_effect=AssertionError("network")))

    def test_verified_offline_archive_replaces_even_a_matching_version_marker(self):
        self.archive.write_bytes(self.data)
        node = self.root / "node"
        node.mkdir()
        (node / ".canvas-poc-version").write_text("24.18.0")
        self.assertEqual(deps.mac_node_seed(self.lock, self.cache, offline=True), self.data)
        deps.bootstrap_node(self.lock, self.cache)
        self.assertEqual((node / "bin/node").read_bytes(), b"good")
        self.curl.assert_not_called()

    def test_bad_or_interrupted_transfer_never_replaces_or_installs(self):
        self.archive.write_bytes(b"old")
        with self.assertRaises(ValueError):
            deps.mac_node_seed(self.lock, self.cache, offline=True)
        self.curl.assert_not_called()
        for error in (None, subprocess.TimeoutExpired("curl", 180), subprocess.CalledProcessError(28, "curl")):
            def interrupted(args, *, check, timeout):
                Path(args[args.index("--output")+1]).write_bytes(b"partial")
                if error:
                    raise error

            self.curl.side_effect = interrupted
            with self.assertRaises(type(error) if error else ValueError):
                deps.bootstrap_node(self.lock, self.cache)
            self.assertEqual(list(self.cache.iterdir()), [self.archive])
            self.assertEqual(self.archive.read_bytes(), b"old")
            self.assertFalse((self.root / "node").exists())

    def test_concurrent_cold_or_damaged_seed_has_one_atomic_verified_result(self):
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

        self.curl.side_effect = transfer
        for damaged in (False, True):
            if damaged:
                self.archive.write_bytes(b"bad")
            with ThreadPoolExecutor(2) as pool:
                futures = [pool.submit(deps.mac_node_seed, self.lock, self.cache) for _ in range(2)]
                self.assertEqual([f.result() for f in futures], [self.data, self.data])
            self.assertEqual(self.archive.read_bytes(), self.data)
            self.assertEqual(list(self.cache.iterdir()), [self.archive])
        self.assertEqual(self.curl.call_count, 4)

    def test_unsafe_cache_and_wrong_platform_fail_before_network(self):
        link = self.root / "alias"
        link.symlink_to(self.cache, target_is_directory=True)
        with self.assertRaises(ValueError):
            deps.mac_node_seed(self.lock, link)
        with patch.object(deps.platform, "machine", return_value="x86_64"), self.assertRaises(ValueError):
            deps.bootstrap_node(self.lock, self.cache)
        self.curl.assert_not_called()
