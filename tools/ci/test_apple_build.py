"""Compiler-level checks for the hosted PR toolchain, plus portable negative cases."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from tools.ci import apple_build as build, verify_native_sdk


class Contracts(unittest.TestCase):
    def test_cache_unsupported_still_compiles_and_preserves_real_errors(self):
        with tempfile.TemporaryDirectory() as root:
            directory = Path(root) / "device"
            with patch.object(build, "fingerprint", return_value=dict(sdk="iphoneos", sdk_build="test")), \
                    patch.object(build, "compile_probe", side_effect=subprocess.CalledProcessError(1, "clang")), \
                    patch.dict(os.environ, AXIOM_PR_CAS="outside"):
                with self.assertRaisesRegex(RuntimeError, "native compilation"):
                    with build.graph("ios-arm64", directory) as (_, store):
                        self.assertEqual((store, os.environ["AXIOM_PR_CAS"]), ("", ""))
                        self.assertEqual(os.environ["AXIOM_PR_SDK"], "iphoneos")
                        raise RuntimeError("native compilation")
                self.assertEqual(os.environ["AXIOM_PR_CAS"], "outside")
                with self.assertRaises(FileExistsError):
                    with build.graph("ios-arm64", directory):
                        self.fail("cannot reuse a prefilled CI graph")

    def test_no_work_or_wrong_bytes_are_not_a_hit(self):
        miss, hit = "-Rcompile-job-cache-miss", "-Rcompile-job-cache-hit"
        for observations in ([("", "a"), ("", "a")], [(miss, "a"), (hit, "b")], [(hit, "a"), (hit, "a")]):
            with tempfile.TemporaryDirectory() as root, patch.object(build, "compile_probe", side_effect=observations):
                self.assertFalse(build.supported({}, Path(root) / "cas", Path(root)))

    def test_platform_and_architecture_are_mandatory(self):
        for sdk, (_, platform, minimum, _) in build.SDK.items():
            for reported, arch in ((platform, "arm64"), ("FOREIGN", "arm64"), (platform, "x86_64"),
                                   (platform, "arm64 x86_64")):
                with patch.object(build, "output", side_effect=[f" platform {reported}\n minos {minimum}", arch]):
                    if platform == reported and arch == "arm64":
                        build.validate_binary(sdk, Path("framework"))
                    else:
                        with self.assertRaises(ValueError):
                            build.validate_binary(sdk, Path("framework"))

    def test_release_does_not_opt_in(self):
        root = Path(__file__).resolve().parents[2]
        workflows = root / ".github/workflows"
        self.assertEqual([p.name for p in workflows.glob("*.yml") if "AXIOM_PR_APPLE_BUILD:" in p.read_text()],
                         ["pr-mac.yml"])
        self.assertNotIn("apple_pr.cmake", (root / "tools/release/build_native_sdk.py").read_text())
        with patch.object(verify_native_sdk, "unqualified_check", return_value=True), \
                patch.object(verify_native_sdk.subprocess, "check_output", return_value="a" * 40), \
                patch.object(verify_native_sdk, "_compile_install") as compile_install:
            with self.assertRaisesRegex(ValueError, "hosted PR"):
                verify_native_sdk.verify("macos-arm64", dict(GITHUB_RUN_ID="1", GITHUB_RUN_ATTEMPT="1",
                                         GITHUB_SHA="a" * 40, AXIOM_PR_APPLE_BUILD="1", GITHUB_EVENT_NAME="push"))
            compile_install.assert_not_called()


@unittest.skipUnless(sys.platform == "darwin", "requires Apple Clang and platform SDKs")
class Compiler(unittest.TestCase):
    def test_compiler_invalidation_and_real_hits(self):
        namespaces = set()
        for target in build.SDK:
            info = build.fingerprint(target)
            namespaces.add(build.key(info))
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp)
                store = path / "cas"
                if not build.supported(info, store, path):
                    self.fail(f"{target} unavailable for local CAS qualification (PR can build cold)")
                _, original = build.compile_probe(info, store, path)
                # Same invocation and path, changing a transitive include.
                (path / "value.hpp").write_text("#define VALUE 13\n")
                header, modified = build.compile_probe(info, store, path)
                self.assertIn("-Rcompile-job-cache-miss", header)
                self.assertNotEqual(original, modified)
                (path / "probe.cpp").write_text('#include "input.hpp"\nint value() { return VALUE+2; }\n')
                source, changed = build.compile_probe(info, store, path)
                self.assertIn("-Rcompile-job-cache-miss", source)
                self.assertNotEqual(modified, changed)
                flags, _ = build.compile_probe(info, store, path, "-O0")
                self.assertIn("-Rcompile-job-cache-miss", flags)
                warm, restored = build.compile_probe(info, store, path)
                self.assertIn("-Rcompile-job-cache-hit", warm)
                self.assertEqual(restored, changed)
        self.assertEqual(len(namespaces), 3)
