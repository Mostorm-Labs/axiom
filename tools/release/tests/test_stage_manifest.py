import hashlib
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release import package_inventory, stage_manifest


class StageManifest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        previous = os.getcwd()
        os.chdir(self.root)
        self.addCleanup(os.chdir, previous)
        (self.root/'out/verified').mkdir(parents=True)
        self.files = {}
        for name in package_inventory.EXPECTED | {'SHA256SUMS', 'release.json'}:
            path = self.root/'out/verified'/name
            path.write_bytes(name.encode())
            self.files[name] = hashlib.sha256(name.encode()).hexdigest()
        self.env = dict(GITHUB_SHA='a'*40, GITHUB_REF='refs/tags/v3.1.0', GITHUB_RUN_ID='42',
                        GITHUB_RUN_ATTEMPT='1', GITHUB_RUN_NUMBER='17', GITHUB_EVENT_NAME='push',
                        GITHUB_JOB='verify-release', GITHUB_REPOSITORY='Mostorm-Labs/axiom',
                        GITHUB_REPOSITORY_ID='1306396623', AXIOM_BUILD_NUMBER='17',
                        GITHUB_ACTOR='alice', GITHUB_ACTOR_ID='55', GITHUB_TRIGGERING_ACTOR='alice',
                        RUNNER_ENVIRONMENT='github-hosted', RUNNER_OS='Linux', RUNNER_TEMP=str(self.root),
                        DELIVERY_FILES=json.dumps({'files':self.files}))

    def test_verified_assets_are_bound_automatically(self):
        output = stage_manifest.stage(self.env)
        record = json.loads(output.read_text())
        self.assertEqual(record['digests'], self.files)
        self.assertEqual((record['run'], record['build'], record['sha']), (42,17,'a'*40))
        with self.assertRaises(FileExistsError):
            stage_manifest.stage(self.env)

    def test_later_attempt_is_recorded_in_manifest(self):
        output = stage_manifest.stage(self.env | {'GITHUB_RUN_ATTEMPT':'2'})
        self.assertEqual(json.loads(output.read_text())['attempt'], 2)

    def test_stage_only_reads_the_exact_candidate_and_fails_closed_on_missing_notes(self):
        env = self.env | {'GITHUB_REF':'refs/tags/v3.1.0-rc.2'}
        with patch.object(stage_manifest.changelist, 'at') as read:
            read.side_effect = ValueError('missing notes')
            with self.assertRaises(ValueError):
                stage_manifest.stage(env)
            read.side_effect = None
            read.return_value.body = '**新增**\n- Web 支持手势。'
            data = json.loads(stage_manifest.stage(env).read_bytes())
            read.assert_called_with('a'*40, '3.1.0', 'full')
            self.assertEqual(data['changelist'], read.return_value.body)

    def test_shadow_workflow_places_manifest_after_verification_without_secrets(self):
        workflow = Path(stage_manifest.__file__).resolve().parents[2] / '.github/workflows/sdk-execute.yml'
        job = workflow.read_text().split('  verify-release:\n', 1)[1].split('  cleanup-delivery:\n', 1)[0]
        verified = job.index('Verify release identity, SDK and demo pairs')
        recorded = job.index('Record verified batch manifest')
        retained = job.index('Retain immutable verified batch manifest')
        cleanup = job.index('Remove batch manifest staging')
        self.assertLess(verified, recorded)
        self.assertLess(recorded, retained)
        self.assertLess(retained, cleanup)
        steps = job[recorded:job.index('Retain only the verified release files', retained)]
        self.assertIn("startsWith(github.ref, 'refs/tags/v')", steps)
        self.assertIn('overwrite: false', steps)
        self.assertNotIn('secrets.', steps)
        self.assertNotIn('AXIOM_SEALED_IDENTITY', steps)

    def test_bad_source_and_changed_asset_leave_no_staging(self):
        for change in ({'GITHUB_EVENT_NAME':'pull_request'}, {'RUNNER_ENVIRONMENT':'self-hosted'},
                       {'AXIOM_BUILD_NUMBER':'18'}, {'GITHUB_RUN_ATTEMPT':'0'}, {'GITHUB_REF':'refs/heads/main'}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                stage_manifest.stage(self.env | change)
            self.assertFalse((self.root/'axiom-batch-42').exists())
        (self.root/'out/verified'/'SHA256SUMS').write_text('changed')
        with self.assertRaises(ValueError):
            stage_manifest.stage(self.env)
        self.assertFalse((self.root/'axiom-batch-42').exists())


if __name__ == '__main__':
    unittest.main()
