"""Keep short CI evidence retention without changing release artifact lifetimes."""
from pathlib import Path
import re
import unittest

WORKFLOWS = Path(__file__).resolve().parents[2] / '.github' / 'workflows'

class ArtifactRetentionPolicyTest(unittest.TestCase):
    def test_all_uploads_have_explicit_retention(self):
        checked = set()
        for path in WORKFLOWS.glob('*.yml'):
            text = path.read_text()
            lines = text.splitlines()
            for i, line in enumerate(lines):
                if not re.search(r'uses: actions/upload-artifact@', line):
                    continue
                checked.add((path.name, i))
                end = i + 1
                while end < len(lines) and not re.match(r'^      - ', lines[end]) and not re.match(r'^  [a-z][a-z0-9-]*:\s*$', lines[end]):
                    end += 1
                block = '\n'.join(lines[i:end])
                with self.subTest(workflow=path.name, line=i+1):
                    self.assertEqual(1, len(re.findall(r'^          retention-days:', block, re.M)))
                    if path.name not in {'sdk-local.yml', 'sdk-preview-release.yml', 'semantic-sdk-producer.yml', 'semantic-sdk-consumer-validation.yml', 'semantic-sdk-release.yml', 'semantic-toolchain-producer.yml', 'skia-sdk-r1-full-producer.yml', 'rn-sdk-release.yml', 'g0-conformance.yml'}:
                        self.assertIn('retention-days: 1', block)
        # Require coverage of every live upload even as workflows are retired.
        uploads = {(path.name, i) for path in WORKFLOWS.glob('*.yml')
                   for i, line in enumerate(path.read_text().splitlines())
                   if 'actions/upload-artifact@' in line and not line.lstrip().startswith('#')}
        self.assertTrue(uploads)
        self.assertEqual(checked, uploads)

    def test_reusable_release_callers_keep_original_lifetimes(self):
        semantic = (WORKFLOWS / 'semantic-sdk-release.yml').read_text()
        self.assertEqual(2, semantic.count('artifact_retention_days: 14'))
        for name in ('semantic-sdk-producer.yml', 'semantic-sdk-consumer-validation.yml'):
            text = (WORKFLOWS / name).read_text()
            self.assertRegex(text, r'artifact_retention_days:[\s\S]*?default: 1')
        conformance = (WORKFLOWS / 'g0-conformance.yml').read_text()
        self.assertIn("inputs.cadence == 'RELEASE' && 30 || 1", conformance)
        preview = (WORKFLOWS / 'sdk-execute.yml').read_text()
        roles = {'protocol-candidate': 'protocol', 'build': '${{ matrix.platform }}',
                 'build-windows': 'windows', 'verify-release': 'metadata'}
        uploads = {}
        for name, body in re.findall(r'^  ([a-z-]+):\n(.*?)(?=^  [a-z-]+:|\Z)', preview, re.M | re.S):
            for step in body.split('\n      - '):
                if 'uses: actions/upload-artifact@' not in step:
                    continue
                self.assertIn(name, roles)
                self.assertNotIn(name, uploads)
                uploads[name] = step.split('        with:\n')[1].strip().splitlines()
                self.assertEqual([line.strip() for line in uploads[name]], [
                    'name: axiom-${{ github.run_id }}-1-' + roles[name],
                    'path: ${{ runner.temp }}/sealed-${{ github.run_id }}/sealed.age',
                    'retention-days: 1', 'compression-level: 0', 'if-no-files-found: error', 'overwrite: false'])
        self.assertEqual(set(uploads), set(roles))
        for text, count, manual, evidence in ((preview, len(roles), 0, 0), ((WORKFLOWS / 'rn-execute.yml').read_text(), 1, 1, 5)):
            self.assertEqual(text.count('actions/upload-artifact@'), count + manual + evidence)
            self.assertEqual(text.count('path: ${{ runner.temp }}/sealed-${{ github.run_id }}/sealed.age'), count)
            self.assertEqual(text.count('path: ${{ runner.temp }}/sealed-${{ github.run_id }}/manual-apple.tar'), manual)
            self.assertEqual(text.count('overwrite: false'), count + manual)
        rn = (WORKFLOWS / 'rn-execute.yml').read_text()
        self.assertIn('inputs.publish && 14 || 1', (WORKFLOWS / 'semantic-toolchain-producer.yml').read_text())
