import unittest
from unittest.mock import Mock

from tools.release.apple_fallback import select_jobs


class AppleFallbackTest(unittest.TestCase):
    def setUp(self):
        self.run = {
            'path': '.github/workflows/sdk-preview-release.yml',
            'head_sha': 'a' * 40, 'head_branch': 'v2.4.0', 'event': 'push',
            'run_attempt': 1, 'status': 'completed', 'conclusion': 'failure',
        }
        self.job = {
            'name': 'react-native / Build native ios-arm64',
            'check_run_url': 'https://api.github.com/repos/Mostorm-Labs/axiom/check-runs/456',
            'labels': ['macos-15'], 'conclusion': 'cancelled',
            'runner_id': 0, 'runner_name': '', 'steps': [],
        }
        self.jobs = [
            self.job,
            {'name': 'react-native / Build native macos-arm64', 'conclusion': 'success'},
            {'name': 'react-native / Package native SDKs', 'conclusion': 'skipped'},
        ]
        self.annotations = [{
            'annotation_level': 'failure',
            'message': 'The job was not acquired by Runner of type hosted even after multiple attempts',
        }]
        self.api = Mock(side_effect={
            'actions/runs/123': self.run,
            'actions/runs/123/attempts/1/jobs': {'jobs': self.jobs},
            'check-runs/456/annotations': self.annotations,
        }.__getitem__)

    def select(self):
        return select_jobs(self.api, '123', 'a' * 40, 'v2.4.0')

    def test_routes_only_job_with_allocation_evidence(self):
        self.assertEqual(self.select(), ['ios-arm64'])
        self.assertEqual(self.api.call_count, 3)

    def test_routes_packaging_when_its_hosted_allocation_failed(self):
        self.jobs.pop()
        self.job['name'] = 'react-native / Package native SDKs'
        self.assertEqual(self.select(), ['package'])

    def test_rejects_wrong_revision_ref_workflow_and_untrusted_event(self):
        for field, value in (
                ('head_sha', 'b' * 40), ('head_branch', 'main'), ('path', 'other.yml'),
                ('event', 'pull_request'), ('run_attempt', 2), ('status', 'in_progress')):
            with self.subTest(field=field):
                original = self.run[field]
                self.run[field] = value
                with self.assertRaises(ValueError):
                    self.select()
                self.run[field] = original

    def test_rejects_cancelled_or_successful_run(self):
        for conclusion in ('cancelled', 'success'):
            with self.subTest(conclusion=conclusion):
                self.run['conclusion'] = conclusion
                with self.assertRaises(ValueError):
                    self.select()

    def test_rejects_ambiguous_job_cancellation_and_capacity_notice(self):
        self.annotations[0].update(
            annotation_level='notice',
            message='Due to capacity constraints, jobs targeting macOS arm64 runners may experience longer queue times.',
        )
        with self.assertRaisesRegex(ValueError, 'no GitHub allocation failure'):
            self.select()

    def test_rejects_build_failure_alongside_allocation_failure(self):
        self.jobs.append({
            **self.job, 'name': 'react-native / Build native macos-arm64',
            'runner_id': 789, 'conclusion': 'failure', 'steps': [{'name': 'Build locked native Runtime'}],
        })
        with self.assertRaisesRegex(ValueError, 'other than Apple allocation'):
            self.select()

    def test_rejects_failed_publication(self):
        self.jobs.append({'name': 'publish-rn-npm', 'conclusion': 'failure'})
        with self.assertRaisesRegex(ValueError, 'other than Apple allocation'):
            self.select()

    def test_rejects_non_hosted_job(self):
        self.job['labels'] = ['self-hosted', 'macOS', 'ARM64']
        with self.assertRaisesRegex(ValueError, 'other than Apple allocation'):
            self.select()

    def test_invalid_run_id_never_reaches_api(self):
        with self.assertRaisesRegex(ValueError, 'numeric Actions run ID'):
            select_jobs(self.api, '123/jobs', 'a' * 40, 'v2.4.0')
        self.api.assert_not_called()
