"""The cache may avoid code generation, never either product graph or query."""
from contextlib import chdir
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from verification.native.platform.tests import check_build_boundary as boundary


class BoundaryTests(unittest.TestCase):
    def exercise(self, *, cached, leak="", omit=False):
        calls = []

        def command(args, *, cwd):
            if "-S" in args:
                label = "on" if "-DAXIOM_BUILD_VERIFICATION=ON" in args else "off"
                directory = Path(args[args.index("-B") + 1])
                self.assertFalse(list(directory.iterdir()))
                (directory / "label").write_text(label)
                self.assertEqual(any("-fcache-compile-job" in arg for arg in args), cached)
                calls.append(("configure", label))
            elif "--build" in args:
                self.assertEqual(args[-1], boundary.PRODUCTION_TARGET)
                calls.append(("build", (Path(args[2]) / "label").read_text()))
            else:
                label = (Path(args[2]) / "label").read_text()
                calls.append((args[4], label))
                if args[4] == "targets" and (label == "on" and not omit or leak == "off"):
                    return " ".join(boundary.VERIFICATION_TARGETS)
                if args[4] == "query" and leak == label + "-query":
                    return boundary.VERIFICATION_TARGETS[0]
            return ""

        with tempfile.TemporaryDirectory() as temp, patch.object(boundary, "run", command), \
                patch.object(boundary, "local_store", return_value=Path(temp) if cached else None):
            boundary.check(Path(temp), cmake="cmake", ninja="ninja", keep=None)
        return calls

    def test_cold_and_warm_both_build_distinct_graphs(self):
        for cached in (True, False):
            self.assertEqual(self.exercise(cached=cached),
                             [(step, graph) for graph in ("on", "off")
                              for step in ("configure", "targets", "build", "query")])
            for opts in [dict(omit=True), dict(leak="off"), dict(leak="on-query"), dict(leak="off-query")]:
                with self.assertRaises(boundary.BoundaryError):
                    self.exercise(cached=cached, **opts)

    def test_only_opt_in_darwin_pr_may_probe(self):
        from tools.ci import apple_build
        for event, opt, compiler, platform in (("push", "1", "", "darwin"), ("pull_request", "", "", "darwin"),
                                                ("pull_request", "1", "other", "darwin"),
                                                ("pull_request", "1", "", "linux")):
            with patch.dict(os.environ, dict(GITHUB_EVENT_NAME=event, AXIOM_PR_BOUNDARY_CACHE=opt,
                                              CXX=compiler)), patch.object(boundary.sys, "platform", platform), \
                    patch.object(apple_build, "fingerprint") as probe:
                self.assertIsNone(boundary.local_store(Path.cwd(), Path.cwd()))
                probe.assert_not_called()

    def test_old_clang_scene_cache_key_and_cold_fallback(self):
        from tools.ci import boundary_compile as launcher
        from subprocess import CompletedProcess

        # Portable compiler double. Keep the preprocessed output identical
        # even on a header edit, so the raw project dependency must invalidate.
        with tempfile.TemporaryDirectory() as temp, chdir(temp):
            home = Path.cwd()
            compiler = str(home / "tool/usr/bin/clang")
            sdk = str(home / "sdk")
            source = home / "runtime/scene/src/input.cpp"
            source.parent.mkdir(parents=True)
            header = source.with_suffix(".h")
            header.write_text("one")
            source.write_text("input")
            obj = "runtime/scene/CMakeFiles/canvas_runtime_scene.dir/src/input.cpp.o"
            path = Path(obj)
            path.parent.mkdir(parents=True)
            cache = Path("private")
            cache.mkdir()
            cmd = [compiler, "-arch", "arm64", "-isysroot", sdk, "-std=c++20",
                   "-MD", "-MT", obj, "-MF", obj+".d", "-o", obj, "-c", str(source)]
            depfile = Path(obj+".d")

            def process(args, **kwargs):
                if "-E" in args:
                    depfile.write_text(f"{obj}: {source} {header}\n")
                    return CompletedProcess(args, 0, b"identical", b"")
                path.write_bytes(b"actual")
                return CompletedProcess(args, 0, b"")

            with patch.object(launcher.subprocess, "run", process), \
                    patch.object(launcher.subprocess, "call", return_value=9) as cold:
                def execute(mode="restore", command=cmd):
                    path.unlink(missing_ok=True)
                    depfile.unlink(missing_ok=True)
                    return launcher.launch(cache, mode, compiler, sdk, command)

                self.assertEqual(execute("save"), 0)
                self.assertEqual(execute(), 0)
                self.assertTrue(depfile.is_file())
                self.assertEqual(path.read_bytes(), b"actual")
                cold.assert_not_called()
                for changed in (header, source):
                    previous = changed.read_text()
                    changed.write_text("two")
                    self.assertEqual(execute(), 9)
                    changed.write_text(previous)
                for token, replacement in (("arm64", "x86_64"), (sdk, "/other"), (compiler, "/clang"),
                                           ("-std=c++20", "-Wall"), ("-std=c++20", "@unverified.rsp")):
                    self.assertEqual(execute(command=[replacement if x == token else x for x in cmd]), 9)
                key, = cache.iterdir()
                key.write_bytes(b"x"*60)
                self.assertEqual(execute(), 9)
                key.unlink()
                self.assertEqual(execute(), 9)
                self.assertFalse(path.exists())
