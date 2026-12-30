"""Use data-only merges. Never configure or execute code from a historical PR."""
import json
import re
from pathlib import Path
import subprocess
import unittest
from unittest.mock import patch

from tools.ci import classify, impact, render_routes as rules, target_checks as checks, targets
from tools.ci.pr_gate import check
from tools.ci.test_impact import Repository
from tools.ci.test_pr_gate import combined, ENV, NATIVE

ROOT = Path(__file__).resolve().parents[2]
CACHE = 'runtime/render/src/skia_render_cache.cpp'
GEOMETRY = 'runtime/render/src/skia_prepared_geometry.cpp'
HEADER = 'runtime/render/src/compact_contour_skia_path.hpp'
DRIVER = 'runtime/render/tests/render_cache_test.cpp'
METAL = 'sdk/native/src/metal_surface.mm'


class Render(Repository):
    def setUp(self):
        super().setUp()
        for path in [rules.MANIFEST, 'sdk/native/CMakeLists.txt', METAL, CACHE, GEOMETRY, HEADER, DRIVER,
                     'runtime/render/src/skia_text_resources.cpp', 'runtime/render/src/skia_scene_renderer.cpp',
                     'runtime/render/tools/embed_binary.py', 'runtime/render/src/cpu_exact_path_kernel.cpp']:
            Path(path).parent.mkdir(parents=True, exist_ok=True)
            Path(path).write_bytes((ROOT / path).read_bytes())
        self.start = self.commit()

    def edit(self, *paths, text='// body\n', **options):
        for path in paths:
            with self.subTest(path=path):
                Path(path).parent.mkdir(parents=True, exist_ok=True)
                with Path(path).open('a') as source:
                    source.write(text)
        return self.plan(self.start, self.commit(), **options)

    def test_render_only_test_does_not_allocate_platforms(self):
        p = self.edit(DRIVER)
        self.assertEqual(p['selected'], ['macos'])
        self.assertIn('render-cache', p['targets'])
        self.assertEqual(p['groups'], ['mac'])
        self.assertTrue(set(p['targets']).isdisjoint(set(rules.EXTENSIONS) -
                                                    rules.registered(Path(rules.MANIFEST).read_text())))

    def test_body_and_direct_include_edges(self):
        p = self.edit(CACHE, HEADER, GEOMETRY, 'runtime/render/src/cpu_exact_path_kernel.cpp')
        self.assertEqual(set(p['selected']), {'macos','apple','android','web','headless','windows','rnw'})
        self.assertTrue({'render-cache','render-geometry','render-cpu','webgl','native-link','apple-build','jni'}
                        <= set(p['targets']))
        self.assertNotIn('rnw-link', p['targets'])
        self.assertTrue(p['simulator'])
        self.assertEqual(p['mac'], 'headless')
        self.assertEqual(len(p['groups']), len(set(p['groups'])))
        p = self.edit('runtime/render/src/skia_text_resources.cpp', METAL)
        self.assertTrue({'metal','render-text','render-headless'} <= set(p['targets']))
        self.assertEqual(p['targets'].count('apple-build'), 1)

    def test_batching_and_run_drivers_on_current_tree(self):
        for stem, task in [('skia_batch', 'render-batch'), ('skia_object_run', 'render-objects')]:
            path = 'runtime/render/tests/' + stem + '_test.cpp'
            Path(path).write_bytes((ROOT / path).read_bytes())
            self.start = self.commit()
            p = self.edit(path)
            self.assertEqual(p['selected'], ['macos'])
            self.assertIn(task, p['targets'])
        p = self.edit(CACHE)
        self.assertTrue(set(rules.EXTENSIONS) <= set(p['targets']))

    def test_host_must_survive_mixed_abi_rn_and_independent_consumers(self):
        for path in ['sdk/native/include/axiom/native.h', 'sdk/react-native/src/specs/NativeAxiom.ts',
                     'sdk/react-native/windows/AxiomModule.h', 'packages/axiom-mcp/src/live-rpc.ts',
                     'sdk/windows/include/axiom/api.h', 'demos/react-native/hosts/windows/AxiomDemo.targets']:
            with self.subTest(path=path):
                p = self.edit(CACHE, path)
                self.assertTrue({'native-link','rnw-link'} <= set(p['targets']))
                self.assertTrue({'rn','rnw','windows'} <= set(p['selected']))
                self.start = p['head']

    def test_public_build_resources_unknown_and_policy_retain_floor(self):
        for path in ['runtime/render/include/canvas/render/public.hpp', rules.MANIFEST,
                     'runtime/render/tools/embed_binary.py','unregistered/x', 'tools/ci/render_routes.py']:
            with self.subTest(path=path):
                p = self.edit(CACHE, path)
                if path == 'unregistered/x':
                    self.assertTrue({'web', 'windows', 'android', 'apple'} <= set(p['selected']))
                    self.assertEqual(p['unknown'], [path])
                    self.start = p['head']
                    continue
                self.assertTrue(classify.CORE <= set(p['selected']))
                self.assertIn('rnw-link', p['targets'])
                if path.endswith('.hpp'):
                    self.assertIn('native-abi', p['targets'])
                if path.endswith('embed_binary.py'):
                    self.assertTrue({'embed-assets','materials'} <= set(p['targets']))
                self.start = p['head']

    def test_platform_condition_mode_delete_move_truncation_and_rollbacks(self):
        self.assertIn('web', self.edit(CACHE, count=2)['selected'])
        for mode in ('legacy', 'compare'):
            p = self.edit(CACHE, mode=mode)
            self.assertTrue(classify.CORE <= set(p['selected']))
            self.assertIn('rnw-link', p['targets'])
        for text in ('#if defined(_WIN32)\n', '#include "foreign/unknown.h"\n', 'extern "C" int p();\n'):
            self.assertTrue(classify.CORE <= set(self.edit(CACHE,text=text)['selected']))
            self.start = self.git('rev-parse','HEAD')
        Path(CACHE).chmod(0o755)
        self.assertIn('rnw-link', self.plan(self.start,self.commit())['targets'])
        Path(DRIVER).unlink()
        Path(GEOMETRY).rename('runtime/render/src/moved.cpp')
        p = self.plan(self.start,self.commit())
        self.assertTrue(classify.CORE <= set(p['selected']))
        self.assertIn('render-cache', p['targets'])
        self.assertIn('render-geometry', p['targets'])

    def test_new_ctests_are_selected_from_the_actual_graph_and_not_dropped(self):
        # Exercise both sides of a graph transition independently of current main.
        original = Path(rules.MANIFEST).read_text()
        for name, _, _ in rules.EXTENSIONS.values():
            original = re.sub(rf'(?m)^ *add_test\(NAME {name} .+$', '', original)
        Path(rules.MANIFEST).write_text(original)
        self.start = self.commit()
        self.assertFalse(rules.registered(original))
        extra = ''.join(f'add_test(NAME {test} COMMAND {target})\n'
                        for test,target,_ in rules.EXTENSIONS.values())
        p = self.edit(rules.MANIFEST, text='\n'+extra)
        self.assertTrue(set(rules.EXTENSIONS) <= set(p['targets']))
        self.start = p['head']
        p = self.edit(DRIVER)
        self.assertTrue(set(rules.EXTENSIONS) <= set(p['targets']))
        Path(rules.MANIFEST).write_text(original)
        p = self.plan(self.start,self.commit())
        self.assertTrue(set(rules.EXTENSIONS) <= set(p['targets']))
        self.assertTrue(classify.CORE <= set(p['selected']))


class Evidence(unittest.TestCase):
    def test_link_only_requires_current_proof_warp_and_mode(self):
        lanes = ['rnw','windows']
        needs = combined(lanes)
        needs['classify']['outputs']['targets'] = json.dumps(['native-link'])
        self.assertFalse(check(lanes, needs, ENV))
        needs['rnw']['outputs']['verified'] = NATIVE + ':windows+native-link'
        self.assertTrue(check(lanes, needs, ENV))
        needs['windows_adapter']['result'] = 'skipped'
        self.assertFalse(check(lanes, needs, ENV))
        needs['windows_adapter']['result'] = 'success'
        needs['classify']['outputs']['targets'] = json.dumps(['rnw-link', 'native-link'])
        self.assertFalse(check(lanes, needs, ENV))
        with self.assertRaises(ValueError):
            targets.validate(['native-link'], ['windows','rnw','rn'])

    def test_no_proof_for_missing_link_or_render_test(self):
        for executor, task, entry in [('rnw','native-link','native_link'),('mac','render-text','ctests')]:
            with patch.dict(checks.os.environ, PR_TARGETS=json.dumps([task])), \
                    patch.object(targets, 'identity', return_value={}), patch.object(checks, 'run'), \
                    patch.object(checks, entry, side_effect=subprocess.CalledProcessError(1,['probe'])), \
                    patch.object(targets, 'emit') as emit, self.assertRaises(subprocess.CalledProcessError):
                checks.main(executor)
            emit.assert_not_called()

    def test_real_registrations(self):
        manifest = (ROOT / rules.MANIFEST).read_text()
        self.assertEqual(rules.registered(manifest), set(rules.EXTENSIONS))
        for task, rows in rules.DRIVERS.items():
            for name, target, stem in rows:
                with self.subTest(test=name):
                    self.assertIn((name, target), rules.declarations(manifest))
                    self.assertEqual(rules.TESTS[task][name], target)
                    source = 'tests/' + stem + '_test.cpp'
                    self.assertTrue(rules.bound(manifest, source))
                    self.assertFalse(rules.bound(manifest.replace('NAME ' + name + ' ', 'NAME Other '), source))
        unrelated = 'add_executable(other src/skia_render_cache.cpp)'
        self.assertFalse(rules.bound(unrelated, 'src/skia_render_cache.cpp'))
