"""The source-free smoke must request the historical Canvas owner and both probes."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import smoke_consumer


class SmokeConsumerEntrypointTest(unittest.TestCase):
    def test_each_platform_enables_poc_and_builds_both_consumers(self):
        cases = [('windows', 'x64', 'canvas_poc01_windows'),
                 ('web', 'wasm', 'canvas_poc01_web'),
                 ('android', 'arm64-v8a', 'canvas_poc01_android'),
                 ('macos', 'arm64', 'canvas_poc01_macos_runner'),
                 ('ios', 'arm64', 'canvas_poc01_ios_runner'),
                 ('ios-simulator', 'arm64', 'canvas_poc01_ios_runner')]
        for platform, arch, target in cases:
            with self.subTest(platform=platform), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                calls = []
                args = ['smoke_consumer.py', '--target', 'test', '--archive', str(root/'sdk.zip'), '--ndk', str(root/'ndk')]
                with mock.patch.object(sys, 'argv', args), \
                     mock.patch.object(smoke_consumer, 'ROOT', root), \
                     mock.patch.object(smoke_consumer, 'SKIA_ROOT', root/'absent-source'), \
                     mock.patch.object(smoke_consumer, 'load_profile', return_value={'schema_version': 2}), \
                     mock.patch.object(smoke_consumer, 'target_definition', return_value={'platform': platform, 'arch': arch}), \
                     mock.patch.object(smoke_consumer, 'verify_archive', return_value={'sdk_id': 'verified'}), \
                     mock.patch.object(smoke_consumer.subprocess, 'run', side_effect=lambda command, **kwargs: calls.append(command)):
                    self.assertEqual(0, smoke_consumer.main())
                self.assertEqual(4, len(calls))
                self.assertIn('-DCANVAS_BUILD_POC01=ON', calls[0])
                self.assertIn('-DCANVAS_POC01_ENABLE_SKIA=ON', calls[0])
                self.assertIn(target, calls[1])
                self.assertIn('canvas_skia_capability_probes', calls[3])


if __name__ == '__main__':
    unittest.main()
