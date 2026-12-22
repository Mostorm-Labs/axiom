import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from tools.ci.classify import LANES
from tools.ci.pr_gate import JOBS, check
from tools.ci.check_full_decisions import check as check_full
from tools.ci.check_regression import check as check_regression
from tools.ci.check_skia_result import check as check_skia


ROOT = Path(__file__).resolve().parents[2]


class GateTests(unittest.TestCase):
    def test_selected_jobs_must_all_succeed(self):
        for lane in LANES:
            good = {"classify": {"result": "success"}}
            good.update({job: {"result": "success"} for job in JOBS[lane]})
            self.assertTrue(check([lane], good), lane)
            for job in JOBS[lane]:
                for result in ("failure", "cancelled", "skipped", "", None):
                    bad = {key: dict(value) for key, value in good.items()}
                    bad[job]["result"] = result
                    self.assertFalse(check([lane], bad), (lane, job, result))
            good["classify"]["result"] = "failure"
            self.assertFalse(check([lane], good))
        self.assertFalse(check([], {"classify": {"result": "success"}}))
        self.assertFalse(check(["unknown"], {"classify": {"result": "success"}}))
        self.assertFalse(check(["web", "web"], {"classify": {"result": "success"}}))

    def test_workflow_calls_gate_with_all_required_results(self):
        workflow = (ROOT / '.github/workflows/pr-gate.yml').read_text()
        gate = workflow.split('  pr-gate:\n', 1)[1]
        self.assertIn('if: ${{ always() }}', gate)
        self.assertIn('if: ${{ cancelled() }}', gate)
        self.assertIn('run: exit 1', gate)
        self.assertIn('if: ${{ !cancelled() }}', gate)
        self.assertIn('NEEDS: ${{ toJSON(needs) }}', gate)
        self.assertIn('python3 -m tools.ci.pr_gate', gate)
        for job in set().union(*map(set, JOBS.values())) | {'classify'}:
            self.assertIn(f'  {job}:\n', workflow)
            self.assertIn(job, gate.split('runs-on:', 1)[0])
        self.assertEqual(workflow.count('name: pr-gate'), 1)

    def test_sdk_uploads_evidence_not_the_build_tree(self):
        workflow = (ROOT / '.github/workflows/ci-sdk.yml').read_text()
        self.assertIn('out/ci-build-${{ matrix.platform }}/evidence', workflow)
        self.assertIn('out/ci-build-${{ matrix.platform }}/sdk-consumer-regressions.xml', workflow)
        self.assertNotIn('path: out/ci-build-${{ matrix.platform }}\n', workflow)
        self.assertIn('retention-days: 3', workflow)

    def test_gate_process_fails_closed_on_bad_environment(self):
        env = {**os.environ, 'SELECTION': 'broken', 'NEEDS': '{}'}
        result = subprocess.run([sys.executable, '-m', 'tools.ci.pr_gate'], cwd=ROOT, env=env, capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        env.update({'SELECTION': '["docs"]', 'NEEDS': json.dumps({'classify': {'result': 'success'}, 'docs': {'result': 'success'}})})
        self.assertEqual(subprocess.run([sys.executable, '-m', 'tools.ci.pr_gate'], cwd=ROOT, env=env, capture_output=True).returncode, 0)

    def test_full_decision_requires_passing_jobs_and_matching_revision(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'platform-release-decision-1.json').write_text(json.dumps({'decision': 'PASS', 'identity': {'sourceCommit': 'abc'}}))
            self.assertTrue(check_full('success', 'success', 1, 'abc', root))
            for job in ('failure', 'cancelled', 'skipped'):
                self.assertFalse(check_full('success', job, 1, 'abc', root))
            self.assertFalse(check_full('success', 'success', 1, 'other', root))
            self.assertFalse(check_full('success', 'success', 2, 'abc', root))

    def test_regression_proof_is_exact_latest_main_push(self):
        good = {'databaseId': 1, 'headSha': 'abc', 'headBranch': 'main', 'event': 'push', 'status': 'completed', 'conclusion': 'success'}
        self.assertTrue(check_regression([good], 'abc'))
        self.assertFalse(check_regression([good], 'other'))
        for field, value in [('event', 'workflow_dispatch'), ('headBranch', 'other'), ('status', 'in_progress'), ('conclusion', 'failure')]:
            self.assertFalse(check_regression([{**good, field: value}], 'abc'))
        self.assertFalse(check_regression([good, {**good, 'databaseId': 2, 'conclusion': 'failure'}], 'abc'))

    def test_skia_selected_result_is_not_silently_skipped(self):
        self.assertTrue(check_skia('none', 'success', 'skipped', 'skipped'))
        self.assertTrue(check_skia('consumer', 'success', 'skipped', 'success'))
        self.assertTrue(check_skia('full', 'success', 'success', 'skipped'))
        self.assertFalse(check_skia('full', 'success', 'skipped', 'skipped'))
        self.assertFalse(check_skia('consumer', 'success', 'skipped', 'cancelled'))
        self.assertFalse(check_skia('', 'success', 'skipped', 'skipped'))
        self.assertFalse(check_skia('none', 'failure', 'skipped', 'skipped'))


if __name__ == '__main__':
    unittest.main()
