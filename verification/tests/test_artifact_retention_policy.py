"""Keep short CI evidence retention without changing release artifact lifetimes."""
from pathlib import Path
import re
import unittest

WORKFLOWS = Path(__file__).resolve().parents[2] / '.github' / 'workflows'

class ArtifactRetentionPolicyTest(unittest.TestCase):
    def test_all_uploads_have_explicit_retention(self):
        count = 0
        for path in WORKFLOWS.glob('*.yml'):
            text = path.read_text()
            lines = text.splitlines()
            for i, line in enumerate(lines):
                if not re.search(r'uses: actions/upload-artifact@', line):
                    continue
                count += 1
                end = i + 1
                while end < len(lines) and not re.match(r'^      - ', lines[end]) and not re.match(r'^  [a-z][a-z0-9-]*:\s*$', lines[end]):
                    end += 1
                block = '\n'.join(lines[i:end])
                with self.subTest(workflow=path.name, line=i+1):
                    self.assertEqual(1, len(re.findall(r'^          retention-days:', block, re.M)))
                    if path.name not in {'sdk-local.yml', 'sdk-preview-release.yml', 'semantic-sdk-producer.yml', 'semantic-sdk-consumer-validation.yml', 'semantic-sdk-release.yml', 'semantic-toolchain-producer.yml', 'skia-sdk-r1-full-producer.yml', 'rn-sdk-release.yml'}:
                        self.assertIn('retention-days: 1', block)
        self.assertGreater(count, 50)

    def test_reusable_release_callers_keep_original_lifetimes(self):
        semantic = (WORKFLOWS / 'semantic-sdk-release.yml').read_text()
        self.assertEqual(2, semantic.count('artifact_retention_days: 14'))
        for name in ('semantic-sdk-producer.yml', 'semantic-sdk-consumer-validation.yml'):
            text = (WORKFLOWS / name).read_text()
            self.assertRegex(text, r'artifact_retention_days:[\s\S]*?default: 1')
        preview = (WORKFLOWS / 'sdk-preview-release.yml').read_text()
        self.assertIn("(github.event_name == 'push' || inputs.publish_release || inputs.web_preview == 'publish') && 90 || 1", preview)
        self.assertIn("inputs.web_preview == 'publish' && 14 || 1", preview)
        rn = (WORKFLOWS / 'rn-sdk-release.yml').read_text()
        self.assertIn("inputs.release_build_number != '' && 30 || 1", rn)
        self.assertIn('retention-days: 90', (WORKFLOWS / 'sdk-local.yml').read_text())
        self.assertIn('inputs.publish && 14 || 1', (WORKFLOWS / 'semantic-toolchain-producer.yml').read_text())
