from pathlib import Path
from threading import Event
import os
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.ci import windows_warm as warm


class Warm(unittest.TestCase):
    def test_hit_and_overlap(self):
        calls = []
        ready = Event()
        def toolchain():
            self.assertTrue(ready.wait(5))
            return 'compiler'
        def execute(*args):
            calls.append(args)
            if args[1] == 'tools/skia/fetch.py':
                ready.set()
        self.assertEqual(warm.prepare(execute, toolchain), 'compiler')
        self.assertEqual(len(calls), 3)
        self.assertTrue(any('--semantic' in args and '--core' in args for args in calls))

    def test_failure_propagates(self):
        for failing in ('toolchain', 'tools/skia/fetch.py', 'pip', '--semantic'):
            def execute(*args):
                if failing in args:
                    raise RuntimeError()
            with self.assertRaises(RuntimeError):
                warm.prepare(execute, lambda: execute('toolchain'))

    @patch.dict(os.environ, {'ProgramFiles(x86)': '/vs'})
    @patch.object(warm.subprocess, 'check_output')
    @patch.object(warm, 'run')
    @patch.object(warm, 'activate')
    def test_side_by_side_and_cold_fallback_recheck(self, activate, run, finder):
        roots = [str(Path.cwd() / name) for name in ('one', 'two')]
        finder.side_effect = lambda args: ('\n'.join(roots) if '-latest' not in args else roots[1]).encode()
        activate.side_effect = [None, {'OK': 1}, None, None, {'OK': 2}, None, None, None]
        self.assertEqual(warm.resolve(), {'OK': 1})
        run.assert_not_called()
        self.assertEqual(warm.resolve(), {'OK': 2})
        run.assert_called_once_with('pwsh', '-NoProfile', '-File', 'tools/ci/windows_install.ps1', roots[1])
        with self.assertRaises(RuntimeError):
            warm.resolve()

    def test_sdk_version_arch_and_required_files(self):
        with tempfile.TemporaryDirectory() as root, patch.object(warm, 'usable', return_value=True), \
                patch.object(warm.shutil, 'which', return_value='MSBuild'):
            env = dict(WINDOWSSDKDIR=root, VCINSTALLDIR=root, VSCMD_ARG_HOST_ARCH='x64',
                       VSCMD_ARG_TGT_ARCH='x64', UCRTVERSION=warm.SDK, WINDOWSSDKVERSION=warm.SDK, PATH='vc')
            for field, sub, files in [('INCLUDE', 'Include', ['um/Windows.h', 'ucrt/stdio.h']),
                                      ('LIB', 'Lib', ['um/x64/kernel32.lib', 'ucrt/x64/ucrt.lib'])]:
                paths = []
                for path in files:
                    f = Path(root)/sub/warm.SDK/path
                    f.parent.mkdir(parents=True)
                    f.touch()
                    paths.append(str(f.parent))
                env[field] = ';'.join(paths)
            self.assertTrue(warm.registered(env))
            for field in ('WINDOWSSDKVERSION', 'VSCMD_ARG_TGT_ARCH', 'UCRTVERSION', 'LIB'):
                self.assertFalse(warm.registered(dict(env, **{field: 'other'})))
            f.unlink()
            self.assertFalse(warm.registered(env))

    def test_only_positive_proof_allows_link_without_host(self):
        self.assertEqual(warm.consumer(['native-link'], True), ('native-link', 'windows+native-link'))
        for tasks in ([], ['rnw-link'], ['native-link', 'rnw-link']):
            self.assertEqual(warm.consumer(tasks, True), ('host', 'windows+rnw'))
        with self.assertRaises(ValueError):
            warm.consumer(['native-link'], False)

    @patch.object(warm, 'run')
    @patch.object(warm.subprocess, 'check_output')
    def test_render_graph_requires_real_pch_and_static_crt(self, commands, run):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            edge = 'cl /MT /Yuheader /Fpcmake.pch /Focanvas_runtime_render.dir/'
            commands.return_value = edge + 'one.obj\n' + edge + 'two.obj\n'
            with self.assertRaises(RuntimeError):
                warm.graph(build)
            (build / 'cmake.pch').write_bytes(b'fixture')
            warm.graph(build)
            run.assert_called_once_with('ninja', '-C', build, 'canvas_runtime_render')
            for invalid in ('/MD', '/MTd'):
                commands.return_value = commands.return_value.splitlines()[0] + '\n' + edge.replace('/MT', invalid)
                with self.assertRaises(RuntimeError):
                    warm.graph(build)

    def test_ninja_reuses_only_matching_units_and_rebuilds_after_input_changes(self):
        # Exercise the same deferred CMake rule on the local compiler. The
        # Windows job separately checks MSVC /Yu and /MT on the real targets.
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            config = root/'tools/ci/windows_pch.cmake'
            config.parent.mkdir(parents=True)
            shutil.copyfile(Path(warm.__file__).with_name(config.name), config)
            (root/'CMakeLists.txt').write_text("""cmake_minimum_required(VERSION 3.23)
project(pr_pch LANGUAGES CXX)
add_executable(canvas_runtime_render a.cpp b.cpp other.cpp)
target_compile_features(canvas_runtime_render PRIVATE cxx_std_20)
target_compile_definitions(canvas_runtime_render PRIVATE FLAG=${FLAG})
set_source_files_properties(other.cpp PROPERTIES COMPILE_DEFINITIONS "LOCAL=1")
""")
            (root/'a.cpp').write_text('#include "input.h"\nint f(){return V;}\n')
            (root/'b.cpp').write_text('#include <iostream>\nint f(); int main(){std::cout << f()+FLAG;}\n')
            (root/'other.cpp').write_text('static_assert(LOCAL == 1);\n')
            header = root/'input.h'
            header.write_text('#define V 1\n')
            def call(*args):
                return subprocess.check_output(args, cwd=root, text=True)
            def configure(flag):
                call('cmake', '-S', '.', '-B', 'build', '-G', 'Ninja', '-DCMAKE_TOOLCHAIN_FILE=' + str(config),
                     '-DCMAKE_BUILD_TYPE=Release', '-DFLAG=' + flag)
            def build():
                return call('cmake', '--build', 'build', '--verbose')
            exe = root / 'build' / ('canvas_runtime_render.exe' if os.name == 'nt' else 'canvas_runtime_render')
            configure('1')
            cold = build()
            self.assertIn('cmake_pch', cold)
            self.assertNotIn('cmake_pch', next(x for x in cold.splitlines() if 'other.cpp' in x))
            self.assertEqual(call(exe), '2')
            self.assertIn('no work to do', build())
            header.write_text('#define V 12\n')
            self.assertIn('a.cpp', build())
            self.assertEqual(call(exe), '13')
            configure('2')
            self.assertIn('cmake_pch', build())
            self.assertEqual(call(exe), '14')
