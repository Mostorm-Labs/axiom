from hashlib import sha256
from io import BytesIO
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
import zipfile

from tools.ci import web_handoff as handoff
from tools.ci.test_pr_gate import ENV, MAC, combined, check


class Join(TestCase):
    def setUp(self):
        root = TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.dest = Path(root.name) / 'sdk'
        self.now = 0
        self.run = dict(id=7, run_attempt=1, head_sha='h', status='in_progress', conclusion=None,
                        event='pull_request', path='.github/workflows/pr-gate.yml')
        self.mac = dict(name=handoff.MAC, run_id=7, run_attempt=1, head_sha='h')
        self.web = dict(self.mac, name=handoff.WEB, status='completed', conclusion='success',
                        created_at='01', started_at='02', completed_at='03', steps=[{'name': 'build'}], runner_id=2)
        self.jobs = {1: [self.web, self.mac]}
        archive = BytesIO()
        with zipfile.ZipFile(archive, 'w') as z:
            z.writestr('axiom-sdk-js.zip', b'installed')
        self.raw = archive.getvalue()
        self.inner = sha256(b'installed').hexdigest()
        self.outer = sha256(self.raw).hexdigest()
        self.item = dict(name=f'ci-sdk-web-mcp-7-1-merge-tree-{self.inner}', id=88, expired=False,
                         workflow_run=dict(id=7, head_sha='h'), size_in_bytes=len(self.raw),
                         digest='sha256:' + self.outer)
        self.items = [self.item]

    def fetch(self, path):
        if path == 'runs/7':
            return self.run
        if path.startswith('runs/7/attempts/'):
            jobs = self.jobs[int(path.split('/')[3])]
            return dict(total_count=len(jobs), jobs=jobs)
        if path.startswith('runs/7/artifacts?'):
            return dict(total_count=len(self.items), artifacts=self.items)
        self.assertEqual(path, 'artifacts/88/zip')
        return self.raw

    def join(self, ready=False):
        def wait(seconds):
            self.now += seconds
            if ready:
                self.web.update(status='completed', conclusion='success')
        return handoff.join(self.fetch, '7', self.run['run_attempt'], 'h', 'merge', 'tree', self.dest,
                            timeout=31, clock=lambda: self.now, sleep=wait)

    def test_late_producer_and_exact_download(self):
        self.web.update(status='in_progress', conclusion=None)
        self.assertEqual(self.join(ready=True), ('7:merge:1:' + self.inner, '88:' + self.outer + ':tree'))
        self.assertEqual(self.now, 15)
        self.assertEqual((self.dest/'axiom-sdk-js.zip').read_bytes(), b'installed')

    def test_superseded_during_download(self):
        original = self.fetch

        def get(path):
            if path.endswith('/zip'):
                self.run.update(status='cancelled')
            return original(path)
        self.fetch = get
        with self.assertRaisesRegex(ValueError, 'Cancelled'):
            self.join()
        self.assertFalse(self.dest.exists())

    def test_recovery_requires_unassigned_mac_and_no_new_producer(self):
        self.run.update(run_attempt=2)
        copy = dict(self.web, run_attempt=2, created_at='04')
        self.jobs[2] = [dict(self.mac, run_attempt=2), copy]
        self.mac.update(conclusion='cancelled', steps=[], runner_id=1, labels=['macos-15'])
        with self.assertRaises(ValueError):
            self.join()
        self.mac.update(runner_id=0)
        copy.update(conclusion='failure')
        with self.assertRaises(ValueError):
            self.join()
        copy.update(conclusion='success', runner_id=3)
        with self.assertRaises(ValueError):
            self.join()
        copy.update(runner_id=2, created_at='01')
        with self.assertRaises(TimeoutError):
            self.join()
        copy.update(created_at='04')
        self.assertEqual(self.join()[0], '7:merge:1:' + self.inner)

    def test_missing_stale_expired_corrupt_ambiguous_failed_or_cancelled(self):
        for obj, changes in (
                (self.item, dict(expired=True)), (self.item, dict(workflow_run=dict(id=8, head_sha='h'))),
                (self.item, dict(digest='sha256:' + '0'*64)), (self.item, dict(size_in_bytes=1)),
                (self.item, dict(name=self.item['name'].replace('tree', 'old'))),
                (self.item, dict(name=self.item['name'].replace('-1-', '-2-'))),
                (self.item, dict(name=self.item['name'].replace(self.inner, 'e'*64))),
                (self.web, dict(conclusion='failure')), (self.web, dict(conclusion='cancelled')),
                (self.run, dict(status='completed')), (self.web, dict(head_sha='old')),
                (self.web, dict(status='in_progress'))):
            old = obj.copy()
            with self.subTest(changes=changes), self.assertRaises((ValueError, TimeoutError)):
                obj.update(changes)
                self.join()
            obj.update(old)
            self.assertFalse(self.dest.exists())
        self.items *= 2
        with self.assertRaises(ValueError):
            self.join()
        self.items.clear()
        with self.assertRaises(TimeoutError):
            self.join()
        self.assertFalse(self.dest.exists())

    def test_gate_requires_both_artifact_identities_and_checkout_tree(self):
        for role in ('web_server', 'mcp', 'headless'):
            needs = combined([role])
            needs['sdk']['outputs']['web_id'] = '999'
            self.assertFalse(check([role], needs, ENV))
        for job in ('sdk', 'headless'):
            needs = combined(MAC)
            needs[job]['outputs']['web_identity'] = '111:' + 'd'*64 + ':' + 'a'*40
            self.assertFalse(check(MAC, needs, ENV))
        needs = combined(MAC)
        needs['classify']['outputs']['plan'] = '{"tree":"different"}'
        self.assertFalse(check(MAC, needs, ENV))

    def test_actual_workflow_orders_producers_and_pure_consumers(self):
        workflows = Path(__file__).resolve().parents[2] / '.github/workflows'
        gate = (workflows/'pr-gate.yml').read_text()
        mac = (workflows/'pr-mac.yml').read_text()
        jobs = gate.split('  headless:\n', 1)[1].split('  mac_bundle:\n', 1)[0]
        self.assertIn('    needs: classify\n', jobs)
        self.assertNotIn('needs.sdk', jobs)
        self.assertEqual(mac.count('runs-on: macos-15'), 1)
        ids = ['native', 'consumer', 'download', 'install', 'server', 'build', 'tests']
        order = [mac.index(' id: ' + name + '\n') for name in ids]
        self.assertEqual(order, sorted(order))
        for role, next_job in (('web_server', 'win_sdk'), ('mcp', 'rn')):
            consumer = gate.split('  ' + role + ':\n', 1)[1].split('\n  ' + next_job + ':', 1)[0]
            self.assertIn('needs: [classify, sdk]', consumer)
            self.assertIn('artifact-ids: ${{ needs.sdk.outputs.web_id }}', consumer)
            if role == 'web_server':
                self.assertIn("needs.classify.outputs.mac != 'headless'", consumer)
