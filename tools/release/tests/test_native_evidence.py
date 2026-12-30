import copy
from pathlib import Path
import unittest

from tools.release import native_evidence


class NativeEvidenceTests(unittest.TestCase):
    def setUp(self):
        self.sha = 'a'*40
        self.outputs = dict(ios_device='11', ios_simulator='12', android_arm='13', android_x64='14', adapter='15')
        names = ['ci-native-evidence-ios-arm64-2', 'ci-native-evidence-ios-simulator-arm64-2',
                 'ci-native-evidence-android-arm64-v8a-2', 'ci-native-evidence-android-x86_64-2',
                 'gt-g0-13-apple-xctest-'+self.sha+'-2']
        self.items = {str(number):dict(id=number, name=name, expired=False, digest='sha256:'+'b'*64,
            size_in_bytes=100, workflow_run=dict(id=42, head_sha=self.sha, repository_id=1306396623,
                                                 head_repository_id=1306396623))
            for number, name in zip(range(11,16), names)}

    def verify(self, outputs=None, attempt='2'):
        return native_evidence.verify(self.outputs if outputs is None else outputs, run='42', attempt=attempt,
                                      sha=self.sha, api=lambda path:copy.deepcopy(self.items[path.rsplit('/',1)[1]]))

    def test_exact_same_attempt_artifact_names_and_ids(self):
        self.assertTrue(self.verify())
        with self.assertRaises(ValueError): self.verify(attempt='1')
        with self.assertRaises(ValueError): self.verify(outputs=self.outputs | {'ios_device':'12'})

    def test_foreign_or_expired_artifacts_are_rejected(self):
        for change in ({'expired':True}, {'name':'ci-native-evidence-ios-arm64-1'},
                       {'workflow_run':{'id':99}}, {'digest':'sha256:bad'}):
            old = copy.deepcopy(self.items['11'])
            self.items['11'].update(change)
            with self.subTest(change=change), self.assertRaises((ValueError, KeyError)):
                self.verify()
            self.items['11'] = old

    def test_native_workflow_produces_attempt_names_and_exports_exact_ids(self):
        root = Path(native_evidence.__file__).resolve().parents[2]
        workflow = (root/'.github/workflows/rn-execute.yml').read_text()
        for base in ('ci-native-evidence-ios-arm64', 'ci-native-evidence-ios-simulator-arm64',
                     'ci-native-evidence-android-arm64-v8a', 'ci-native-evidence-android-x86_64'):
            self.assertIn('name: '+base+'-${{ github.run_attempt }}', workflow)
        self.assertIn('name: gt-g0-13-apple-xctest-${{ github.sha }}-${{ github.run_attempt }}', workflow)
        for role in self.outputs:
            step = 'adapter_upload' if role == 'adapter' else role
            self.assertIn(role+': ${{ steps.'+step+'.outputs.artifact-id }}', workflow)
