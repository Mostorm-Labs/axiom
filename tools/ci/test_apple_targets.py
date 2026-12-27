"""Static four-tree selection and actual hosted-result contracts."""
from copy import deepcopy
import json
from pathlib import Path
import unittest
from unittest.mock import patch

from tools.ci import apple_targets as apple, impact, pr_gate, target_checks
from tools.ci.test_impact import Repository
from tools.ci.test_pr_gate import combined, ENV

ROOT = Path(__file__).resolve().parents[2]
IOS = 'demos/react-native/hosts/ios/'
MAC = 'demos/react-native/hosts/macos/macos/AxiomSdkConsumer/AppDelegate.swift'
HOST = 'verification/sdk_controller/apple_host_test.mm'
DEVICE, SIM = 'cmake/ios.toolchain.cmake', 'cmake/ios-simulator.toolchain.cmake'
ADAPTER = 'verification/native/platform/apple/'
METAL = 'sdk/native/src/metal_surface.mm'
CPU = 'runtime/render/src/cpu_exact_path_kernel.cpp'
SHARED = 'runtime/semantic/src/change_set.cpp'
CASES = {
    MAC: ({apple.DESKTOP}, 'rn-macos'),
    HOST: ({apple.DESKTOP}, 'apple-host'),
    DEVICE: ({apple.DEVICE}, ''),
    SIM: ({apple.SIM}, ''),
    **{IOS + source: (apple.IOS, 'rn-ios') for source in (
        'AxiomDemoFiles.mm', 'AxiomDemoGlass.mm', 'ios/AxiomSdkConsumer/AppDelegate.swift',
        'ios/AxiomSdkConsumer/LaunchScreen.storyboard')},
    **{ADAPTER + source: ({'adapter'}, '') for source in (
        'src/apple_harness_adapter.cpp', 'src/apple_input_bridge.cpp', 'src/apple_profile.cpp',
        'src/apple_surface_host.mm', 'tests/apple_harness_adapter_test.cpp')},
}


class Slices(Repository):
    def setUp(self):
        super().setUp()
        for name in {*CASES, *(row[1] for row in apple.PRIVATE.values()), METAL, CPU, SHARED,
                     'runtime/render/CMakeLists.txt', 'sdk/native/include/axiom/native.h'}:
            self.write(name, (ROOT / name).read_text())
        self.start = self.commit()

    def edit(self, *paths, **kw):
        for name in paths:
            path = Path(name)
            path.parent.mkdir(parents=True, exist_ok=True)
            with path.open("a") as f:
                f.write("\n# local setting\n" if name in apple.TOOLCHAINS else "\n// implementation\n")
        return self.plan(self.start, self.commit(), **kw)

    def test_host_inputs_and_individual_slices(self):
        self.assertEqual(CASES.keys(), apple.PRIVATE.keys())
        for name, (roles, task) in CASES.items():
            with self.subTest(path=name):
                plan = self.edit(name, count=1)
                self.assertEqual(plan['apple_targets'], sorted(roles))
                self.assertEqual(plan['reasons'][0]['apple_targets'], sorted(roles))
                self.assertEqual(plan['targets'], task.split())
                if 'apple' in plan['selected']:
                    self.assertEqual(plan['simulator'], apple.SIM in roles)
                self.start = plan['head']

    def test_union_and_boundaries(self):
        for paths, roles, obligations in (
            ((DEVICE, SIM), apple.IOS, set()),
            ((SIM, MAC), {apple.SIM, apple.DESKTOP}, {'rn-macos'}),
            ((IOS + 'AxiomDemoGlass.mm', MAC), apple.ALL - {'adapter'}, {'rn-macos', 'rn-ios'}),
            ((CPU,), {apple.DESKTOP, apple.DEVICE}, {'apple-runtime', 'render-cpu'}),
            ((CPU, SIM), apple.ALL - {'adapter'}, {'apple-runtime'}),
            ((SHARED,), apple.ALL - {apple.SIM}, set()),
            ((METAL,), apple.ALL, {'apple-build', 'metal'}),
            (('tools/axiom-cli/main.cpp',), {apple.DESKTOP}, {'cli-mac'}),
            (('verification/w5-headless/example.test.mjs',), {apple.DESKTOP}, set()),
            (('packages/axiom-mcp/headless/owner.mjs', 'tools/axiom-cli/main.cpp'),
             {apple.DESKTOP}, {'cli-mac'}),
            ((DEVICE, 'tools/axiom-cli/main.cpp'), {apple.DESKTOP, apple.DEVICE}, {'cli-mac'}),
            (('sdk/native/include/axiom/native.h',), apple.ALL, {'native-abi', 'apple-build'}),
            (('runtime/render/CMakeLists.txt',), apple.ALL, {'apple-build'}),
            ((SIM, 'new-unclassified/unknown'), apple.ALL, set()),
        ):
            with self.subTest(inputs=paths):
                plan = self.edit(*paths)
                self.assertEqual(plan['apple_targets'], sorted(roles))
                self.assertLessEqual(obligations, set(plan['targets']))
                self.assertEqual(len(plan['targets']), len(set(plan['targets'])))
                self.start = plan['head']

    def test_missing_graph_and_non_literal_toolchain_cannot_reduce(self):
        self.write(DEVICE, 'include(other.cmake)\n')
        p = self.plan(self.start, self.commit())
        self.assertEqual(set(p['apple_targets']), apple.ALL)
        Path(SIM).rename('cmake/moved.cmake')
        p = self.plan(p['head'], self.commit())
        self.assertEqual(set(p['apple_targets']), apple.ALL)
        with self.assertRaises(ValueError):
            self.plan(self.start, p['head'], count=999)

    def test_policy_and_trusted_base(self):
        p = self.edit(DEVICE)
        old = self.plan(self.start, p['head'], mode='legacy')
        self.assertEqual(set(old['apple_targets']), apple.ALL)
        del old['apple_targets']  # old trusted base has no split receipts
        union = impact.apply_floor(deepcopy(p), old)
        self.assertEqual(set(union['apple_targets']), apple.ALL)
        self.assertEqual(set(union['trusted_apple_targets']), apple.ALL)
        self.assertEqual(set(self.edit('tools/ci/targets.py')['apple_targets']), apple.ALL)

    def test_changed_platform_conditions_keep_simulator(self):
        with Path(CPU).open('a') as f:
            f.write('\n#if TARGET_OS_SIMULATOR\n#endif\n')
        plan = self.plan(self.start, self.commit())
        self.assertIn('apple-build', plan['targets'])
        self.assertEqual(set(plan['apple_targets']), apple.ALL)

    def test_ordinary_cpp_exception_excludes_moves_and_new_dependencies(self):
        with Path(SHARED).open('a') as stream:
            stream.write('\n#include "optional_apple_dependency.hpp"\n')
        before = self.commit()
        self.assertEqual(set(self.plan(self.start, before)['apple_targets']), apple.ALL)
        Path(SHARED).rename('runtime/semantic/src/other.cpp')
        self.assertEqual(set(self.plan(before, self.commit())['apple_targets']), apple.ALL)


class Receipts(unittest.TestCase):
    def test_host_mac_targets_execute_once(self):
        with patch.object(target_checks, 'rn_host') as host:
            tasks = {'rn-apple', 'rn-ios', 'rn-macos'}
            self.assertEqual(target_checks.mac(tasks), tasks)
            self.assertEqual([c.args[0] for c in host.call_args_list], ['ios', 'macos'])
            self.assertEqual(set(host.call_args_list[0].args[1]), apple.IOS)
            self.assertEqual(set(host.call_args_list[1].args[1]), {apple.DESKTOP})

    def test_target_specific_steps_and_gate(self):
        for roles in ([apple.DEVICE], [apple.SIM], ['adapter'], sorted(apple.IOS), sorted(apple.ALL)):
            lanes = ['apple'] + (['macos'] if apple.DESKTOP in roles else [])
            needs = combined(lanes, 'true' if apple.SIM in roles else 'false', roles=roles)
            self.assertTrue(pr_gate.check(lanes, needs, ENV))
            for job in ('apple', 'apple_adapter'):
                bad = deepcopy(needs)
                bad[job]['result'] = 'skipped' if needs[job]['result'] == 'success' else 'success'
                self.assertFalse(pr_gate.check(lanes, bad, ENV))
            for field, value in (('tree', 'e'*40), ('apple_targets', []), ('uploads', {}), ('steps', [])):
                bad = deepcopy(needs)
                out = bad['mac_bundle']['outputs']
                out['evidence'] = json.dumps(dict(json.loads(out['evidence']), **{field: value}))
                self.assertFalse(pr_gate.check(lanes, bad, ENV))
            for step in ['device', 'simulator', 'native', 'adapter']:
                bad = deepcopy(needs)
                out = bad['mac_bundle']['outputs']
                out[step] = 'skipped' if out[step] == 'success' else 'success'
                self.assertFalse(pr_gate.check(lanes, bad, ENV))

    def test_missing_or_swapped_sdk_rejected(self):
        for roles in ([], ['invalid'], [apple.DESKTOP], [apple.SIM], [apple.DEVICE]*2):
            with self.assertRaises(ValueError):
                apple.validate(roles, ['apple'], False, ['rn-ios'])
        with self.assertRaises(ValueError):
            apple.validate([apple.DESKTOP, apple.DEVICE], ['apple','macos'], False, ['apple-build'])

    def test_old_bundle_before_new_classification_does_not_qualify(self):
        needs = combined(['apple'], 'false', roles=[apple.DEVICE])
        dispatch = needs['classify']['outputs']
        dispatch['plan'] = json.dumps(dict(json.loads(dispatch['plan']), attempt=2))
        mac = needs['mac_bundle']['outputs']
        proof = json.loads(mac['evidence'])
        proof['source'] = proof['source'].rsplit(':', 1)[0] + ':1'
        mac['evidence'] = json.dumps(proof)
        self.assertFalse(pr_gate.check(['apple'], needs, ENV))
