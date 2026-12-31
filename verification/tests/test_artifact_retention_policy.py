"""Keep CI evidence short-lived and recoverable release batches together."""
from pathlib import Path
import re
import unittest

WORKFLOWS = Path(__file__).resolve().parents[2] / '.github' / 'workflows'
RELEASE_RETENTION = "retention-days: ${{ (startsWith(github.ref, 'refs/tags/v') && (github.event_name == 'push' || (github.event_name == 'workflow_dispatch' && github.event.inputs.publish_release == 'true' && github.event.inputs.reviewed_sha == github.sha))) && startsWith(github.ref, 'refs/tags/v') && (fromJSON(vars.AXIOM_RELEASE_RETENTION_DAYS || '7') <= fromJSON(github.retention_days) && fromJSON(vars.AXIOM_RELEASE_RETENTION_DAYS || '7') || fromJSON(github.retention_days)) || 1 }}"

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
                    is_recovery = path.name in {'sdk-execute.yml', 'rn-execute.yml'} and (
                        'outputs.approved_files' in block or 'axiom-release-batch-' in block)
                    if path.name == 'web-formal.yml':
                        self.assertIn(RELEASE_RETENTION.replace('refs/tags/v','refs/tags/web-v'),block)
                        self.assertIn('overwrite: false',block)
                    elif is_recovery:
                        self.assertIn(RELEASE_RETENTION, block)
                    elif path.name not in {'sdk-local.yml', 'sdk-preview-release.yml', 'semantic-sdk-producer.yml', 'semantic-sdk-consumer-validation.yml', 'semantic-sdk-release.yml', 'semantic-toolchain-producer.yml', 'skia-sdk-r1-full-producer.yml', 'rn-sdk-release.yml', 'g0-conformance.yml'}:
                        self.assertIn('retention-days: 1', block)
        # Require coverage of every live upload even as workflows are retired.
        uploads = {(path.name, i) for path in WORKFLOWS.glob('*.yml')
                   for i, line in enumerate(path.read_text().splitlines())
                   if 'actions/upload-artifact@' in line and not line.lstrip().startswith('#')}
        self.assertTrue(uploads)
        self.assertEqual(checked, uploads)

    def test_reusable_release_callers_keep_bounded_recovery_lifetimes(self):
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
        sources = {'protocol-candidate':'candidate','build':'web_artifact',
                   'build-windows':'desktop_artifact','verify-release':'collect'}
        uploads = {}
        for name, body in re.findall(r'^  ([a-z-]+):\n(.*?)(?=^  [a-z-]+:|\Z)', preview, re.M | re.S):
            for step in body.split('\n      - '):
                if 'uses: actions/upload-artifact@' not in step:
                    continue
                self.assertIn(name, roles)
                if 'axiom-release-batch-' in step:
                    self.assertEqual(name, 'verify-release')
                    self.assertIn('name: axiom-release-batch-${{ github.run_attempt }}.json', step)
                    self.assertIn(RELEASE_RETENTION, step)
                    self.assertIn('overwrite: false', step)
                    continue
                if '}}-npm' in step:
                    self.assertEqual(name,'build')
                    self.assertIn('path: ${{ steps.npm_artifact.outputs.approved_files }}',step)
                    self.assertIn('overwrite: false',step)
                    self.assertIn('if-no-files-found: error',step)
                    continue
                self.assertNotIn(name, uploads)
                uploads[name] = step.split('        with:\n')[1].strip().splitlines()
                self.assertEqual([line.strip() for line in uploads[name]], [
                    'name: axiom-${{ github.run_id }}-${{ github.run_attempt }}-' + roles[name],
                    "path: ${{ steps." + sources[name] + ".outputs.approved_files || (!contains(github.ref, '-rc.') && "
                    "format('{0}/sealed-{1}/sealed.age', " + ('steps.workroot.outputs.root' if name == 'build-windows' else 'runner.temp') +
                    ", github.run_id)) || '' }}",
                    RELEASE_RETENTION, 'compression-level: 0', 'if-no-files-found: error', 'overwrite: false'])
        self.assertEqual(set(uploads), set(roles))
        for text, count, evidence in ((preview, len(roles), 2), ((WORKFLOWS / 'rn-execute.yml').read_text(), 1, 5)):
            self.assertEqual(text.count('actions/upload-artifact@'), count + evidence)
            self.assertEqual(text.count('outputs.approved_files'), count + int(text == preview))
            self.assertEqual(text.count("format('{0}/sealed-{1}/sealed.age'"), count)
            if text != preview:
                self.assertIn("steps.native_artifact.outputs.approved_files || (!contains(github.ref, '-rc.')",text)
            self.assertNotIn('manual-apple.tar', text)
            self.assertEqual(text.count('overwrite: false'), count + (2 if text == preview else 0))
        rn = (WORKFLOWS / 'rn-execute.yml').read_text()
        self.assertIn('inputs.publish && 14 || 1', (WORKFLOWS / 'semantic-toolchain-producer.yml').read_text())
