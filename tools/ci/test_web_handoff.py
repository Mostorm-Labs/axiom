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
        self.mac = dict(name=handoff.MAC, run_id=7, run_attempt=1, head_sha='h', id=4, runner_id=3,
                        runner_name='hosted', labels=['macos-15'], status='in_progress', conclusion=None,
                        started_at='02', completed_at=None)
        self.refs = {k: dict(ref=f'refs/pull/8/{k}', object=dict(type='commit', sha=v))
                     for k, v in (('head', 'h'), ('merge', 'merge'))}
        self.web = dict(self.mac, name=handoff.WEB, labels=["ubuntu-24.04"], id=5, status='completed', conclusion='success',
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

    def test_exact_live_proxy_only(self):
        name = 'headless / Apple request bundle merge macos-arm64,w5-browser,w5-owner'
        proxy = dict(self.mac, name=name, labels=['ubuntu-24.04'])
        def read():
            return handoff.producer(self.fetch, '7', 1, 'h', 'mac-ci-arm64-02', proxy=(4,name))
        self.jobs[1] = [self.web, proxy]
        self.assertEqual(read()[0], 1)
        for others in ([self.mac, proxy], [proxy, proxy], [dict(proxy, id=9)],
                       [dict(proxy, status='completed')], [dict(proxy, labels=['macos-15'])]):
            self.jobs[1] = [self.web, *others]
            with self.assertRaises(ValueError):
                read()

    def fetch(self, path):
        if path.startswith('git/ref/pull/8/'):
            return self.refs[path.split('/')[-1]]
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
                            runner='hosted', ref='refs/pull/8/merge', timeout=31, clock=lambda: self.now, sleep=wait)

    def test_wrong_platform_is_not_a_linux_receipt(self):
        self.web["labels"] = ["macos-15"]
        with self.assertRaisesRegex(ValueError, "wrong-platform"):
            self.join()

    def test_linux_step_required_before_handoff(self):
        for result in ('skipped', 'failure', 'cancelled', 'success'):
            self.web['steps'] = [dict(name='Linux installed Web checks', conclusion=result)]
            def run():
                return handoff.join(self.fetch, '7', 1, 'h', 'merge', 'tree', self.dest,
                                    runner='hosted', ref='refs/pull/8/merge', portable=True)
            if result == 'success':
                run()
            else:
                with self.assertRaises(ValueError):
                    run()
                self.assertFalse(self.dest.exists())

    def test_late_producer_and_exact_download(self):
        self.web.update(status='in_progress', conclusion=None)
        self.assertEqual(self.join(ready=True), ('7:merge:1:' + self.inner, '88:' + self.outer + ':tree'))
        self.assertEqual(self.now, 15)
        self.assertEqual((self.dest/'axiom-sdk-js.zip').read_bytes(), b'installed')

    def test_queued_requires_this_assigned_consumer_even_when_other_jobs_are_running(self):
        self.run.update(status='queued')
        self.jobs[1].append(dict(self.mac, id=12, name='another active job'))
        for change in (dict(status='queued'), dict(status='completed'), dict(conclusion='cancelled'),
                       dict(runner_name='different'), dict(runner_id=0), dict(labels=['self-hosted']),
                       dict(id=0), dict(started_at=None), dict(completed_at='09'),
                       dict(run_attempt=2), dict(head_sha='other'), dict(run_id=8)):
            old = self.mac.copy()
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.mac.update(change)
                self.join()
            self.mac.update(old)
            self.assertFalse(self.dest.exists())
        self.assertEqual(self.join()[1], '88:' + self.outer + ':tree')

    def test_transient_queue_with_late_producer_and_running_then_queued(self):
        original = self.fetch
        states = iter(('queued', 'in_progress', 'queued'))
        self.web.update(status='queued', conclusion=None)

        def get(path):
            if path == 'runs/7':
                self.run.update(status=next(states))
            return original(path)
        self.fetch = get
        self.assertEqual(self.join(ready=True)[0], '7:merge:1:' + self.inner)
        self.assertEqual(self.now, 15)

    def test_no_job_substitution_while_queued(self):
        self.run.update(status='queued')
        self.web.update(status='queued', conclusion=None)
        original = self.fetch

        def get(path):
            if self.now and 'jobs?' in path:
                self.web.update(id=91)
            return original(path)
        self.fetch = get
        with self.assertRaisesRegex(ValueError, 'Jobs changed'):
            self.join(ready=True)
        self.assertFalse(self.dest.exists())

    def test_identity_or_evidence_changed_mid_join(self):
        original = self.fetch
        for obj, changes in (
                (self.run, dict(status='completed', conclusion='cancelled')),
                (self.run, dict(status='queued', conclusion='failure')), (self.run, dict(status='waiting')),
                (self.run, dict(run_attempt=2)), (self.run, dict(event='push')),
                (self.run, dict(id=9)), (self.run, dict(head_sha='next')), (self.run, dict(path='other')),
                (self.refs['head']['object'], dict(sha='new')), (self.refs['merge']['object'], dict(sha='new')),
                (self.refs['head'], dict(ref='refs/pull/9/head')),
                (self.refs['merge']['object'], dict(type='tree')),
                (self.mac, dict(status='completed')), (self.mac, dict(id=41)), (self.mac, dict(runner_id=7)),
                (self.web, dict(id=51)), (self.web, dict(conclusion='failure')),
                (self.web, dict(status='queued', conclusion=None)),
                (self.item, dict(expired=True)), (self.item, dict(id=42)),
                (self.item, dict(digest='sha256:' + 'a'*64))):
            def get(path):
                if path.endswith('/zip'):
                    obj.update(changes)
                return original(path)
            previous = obj.copy()
            self.fetch = get
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                self.join()
            obj.update(previous)
            self.assertFalse(self.dest.exists())

    def test_no_output_for_truncation_duplicates_and_deadline_even_with_queued_run(self):
        self.run.update(status='queued')
        original = self.fetch
        for part in ('jobs', 'artifacts'):
            def get(path):
                result = original(path)
                if part+'?' in path:
                    result['total_count'] += 1
                return result
            self.fetch = get
            with self.assertRaises(ValueError):
                self.join()
        self.fetch = original
        for job in (self.mac, self.web):
            self.jobs[1].append(job.copy())
            with self.assertRaises(ValueError):
                self.join()
            self.jobs[1].pop()

        def late(path):
            if path.endswith('/zip'):
                self.now += 32
            return original(path)
        self.fetch = late
        with self.assertRaises(TimeoutError):
            self.join()
        self.assertFalse(self.dest.exists())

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

    def fourth_attempt(self):
        # Run 52332346688: three unassigned Macs, one successful Linux build.
        self.run.update(run_attempt=4)
        for number in range(1, 5):
            mac = dict(self.mac, run_attempt=number, id=10*number)
            if number < 4:
                mac.update(status='completed', conclusion='cancelled', steps=[], runner_id=0, runner_name='')
            web = dict(self.web, run_attempt=number, id=10*number+1,
                       created_at='01' if number == 1 else f'{number+3:02}')
            self.jobs[number] = [mac, web]

    def test_fourth_attempt_finds_original_web(self):
        self.fourth_attempt()
        self.assertEqual(self.join()[0], '7:merge:1:' + self.inner)
        self.assertEqual((self.dest / 'axiom-sdk-js.zip').read_bytes(), b'installed')

    def test_fourth_attempt_refuses_broken_chain(self):
        for change, reason in (
                (lambda jobs: jobs[0].update(runner_id=9), 'unassigned Mac'),
                (lambda jobs: jobs.pop(), 'wrong-platform'),
                (lambda jobs: jobs[1].update(steps=[dict(name='changed')]), 'Unverified carried'),
                (lambda jobs: jobs[1].update(head_sha='other'), 'unrelated')):
            with self.subTest(reason=reason):
                self.fourth_attempt()
                change(self.jobs[2])
                with self.assertRaisesRegex(ValueError, reason):
                    self.join()
                self.assertFalse(self.dest.exists())

    def test_fourth_attempt_rechecks_chain_after_download(self):
        self.fourth_attempt()
        fetch = self.fetch

        def changed(path):
            data = fetch(path)
            if path == 'artifacts/88/zip':
                self.jobs[2][1]['id'] += 1
            return data

        self.fetch = changed
        with self.assertRaisesRegex(ValueError, 'changed during download'):
            self.join()
        self.assertFalse(self.dest.exists())

    def test_recovery_requires_unassigned_mac_and_no_new_producer(self):
        self.run.update(run_attempt=2)
        copy = dict(self.web, run_attempt=2, created_at='04')
        self.jobs[2] = [dict(self.mac, run_attempt=2), copy]
        self.mac.update(conclusion='cancelled', steps=[], runner_id=1, runner_name='', labels=['macos-15'])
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


class Transport(TestCase):
    def test_budget_and_hard_errors(self):
        from unittest.mock import patch
        from urllib.error import HTTPError

        def error(status, delay="0"):
            return HTTPError("fixture", status, "", {"Retry-After": delay}, None)

        waits = []
        with patch.object(handoff, "read_once", side_effect=[
                TimeoutError(), error(429, "40"), error(503), b"ok"]):
            self.assertEqual(handoff.fetch("fixture", sleep=waits.append), b"ok")
        self.assertEqual(waits, [10, 40, 90])
        for failure in [error(401), error(403), error(404), error(409), error(429, "300"),
                        ValueError("digest"), ConnectionResetError()]:
            with patch.object(handoff, "read_once", side_effect=failure) as get:
                with self.assertRaises(type(failure)):
                    handoff.fetch("fixture", sleep=lambda _: None)
                self.assertEqual(get.call_count, 4 if isinstance(failure, ConnectionResetError) else 1)


class PortableConsumer(TestCase):
    def test_immutable_demo_exchange(self):
        payload = (3).to_bytes(4, 'little') + b'AXMB' + b'X' * 64
        stream = BytesIO()
        with zipfile.ZipFile(stream, 'w') as archive:
            packet = handoff.compact_export(payload, b'absent')
            archive.writestr('browser.packet', packet)
        raw = stream.getvalue()
        item = dict(id=91, name='browser-7-1-merge-tree-sdk-' + sha256(packet).hexdigest(),
                    expired=False, workflow_run=dict(id=7, head_sha='head'),
                    digest='sha256:' + sha256(raw).hexdigest(), size_in_bytes=len(raw))

        def exchange(items, data=raw):
            def get(path):
                if path == 'runs/7/artifacts?per_page=100':
                    return dict(artifacts=items, total_count=len(items))
                self.assertEqual(path, 'artifacts/91/zip')
                return data
            return handoff.browser_copy(get, '7', 1, 'head', 'merge', 'tree', 'sdk')

        self.assertEqual(exchange([item]), payload)
        for items in ([], [item,item], [dict(item, expired=True)], [dict(item, digest='wrong')],
                      [dict(item, name=item['name'].replace('sdk', 'wrong'))],
                      [dict(item, name=item['name'].replace('7-1', '7-2'))],
                      [dict(item, workflow_run=dict(id=8,head_sha='head'))]):
            with self.assertRaises(ValueError):
                exchange(items)
        with self.assertRaises(ValueError):
            exchange([item], raw[:-1])

    def test_reconstruction_rejects_wrong_font_and_offset(self):
        data = b'1234AXMB' + b'font' * 500
        packet = handoff.compact_export(data, b'font' * 490)
        self.assertEqual(handoff.restore_export(packet, b'font' * 490), data)
        for wrong in [packet, packet[:32] + b'XXXX' + packet[36:]]:
            with self.assertRaises(ValueError):
                handoff.restore_export(wrong, b'other')

    def test_portable_only_on_linux(self):
        from tools.ci import portable_web
        from unittest.mock import patch
        with patch.object(portable_web.sys, 'platform', 'darwin'), self.assertRaises(ValueError):
            portable_web.main()

    def test_w5_browser_capture_handoff_and_negative_cases(self):
        payload = b'{"format":"axiom-w5-browser-capture-v1","revision":"merge","checkpoint":{}}'
        inner = sha256(payload).hexdigest()
        stream = BytesIO()
        with zipfile.ZipFile(stream, 'w') as archive:
            archive.writestr('w5-browser-in.json', payload)
        raw = stream.getvalue()
        outer = 'sha256:' + sha256(raw).hexdigest()
        item = dict(id=77, name='w5-browser-in-7-1-merge-tree-sdk-' + inner,
                    expired=False, workflow_run=dict(id=7, head_sha='head'),
                    digest=outer, size_in_bytes=len(raw))

        def exchange(items, data=raw):
            def get(path):
                if path == 'runs/7/artifacts?per_page=100':
                    return dict(artifacts=items, total_count=len(items))
                self.assertEqual(path, 'artifacts/77/zip')
                return data
            return handoff.w5_browser_copy(get, '7', 1, 'head', 'merge', 'tree', 'sdk')

        self.assertEqual(exchange([item]), (payload, f'77:{outer}:{inner}'))
        for items in ([], [item, item], [dict(item, expired=True)], [dict(item, digest='wrong')],
                      [dict(item, name=item['name'].replace('sdk', 'wrong'))],
                      [dict(item, name=item['name'].replace('7-1', '7-2'))],
                      [dict(item, workflow_run=dict(id=8, head_sha='head'))]):
            with self.assertRaises(ValueError):
                exchange(items)
        with self.assertRaises(ValueError):
            exchange([item], raw[:-1])


class EvidenceUpload(TestCase):
    def test_lost_ack_reconciles_exact_immutable_bytes(self):
        from tools.ci import pr_evidence
        from unittest.mock import patch
        with TemporaryDirectory() as tmp:
            source, output = Path(tmp)/"native.json", Path(tmp)/"output"
            source.write_bytes(b"original")
            env = dict(SOURCE=str(source), NAME='native', GITHUB_OUTPUT=str(output), GITHUB_RUN_ID='17',
                       GITHUB_SHA='merge', GITHUB_RUN_ATTEMPT='1', PR_HEAD='head', RUNNER_NAME='mac',
                       ACK='', DIGEST='', OUTCOME='failure')
            stream = BytesIO()
            with zipfile.ZipFile(stream, 'w') as archive:
                archive.writestr(source.name, source.read_bytes())
            raw = stream.getvalue()
            run = dict(id=17, head_sha='head', status='in_progress', run_attempt=1,
                       event='pull_request',path='.github/workflows/pr-gate.yml')
            job = dict(id=11, runner_id=5, runner_name='mac', status='in_progress', run_attempt=1,
                       run_id=17, head_sha='head', name=handoff.MAC, labels=['macos-15'])
            items = []
            def fetch(path):
                return {'runs/17':run, 'runs/17/attempts/1/jobs?per_page=100':dict(jobs=[job],total_count=1),
                        'runs/17/artifacts?per_page=100':dict(artifacts=items,total_count=len(items)),
                        'artifacts/21/zip':raw}[path]
            with patch.object(pr_evidence,'fetch',fetch), patch.object(
                    pr_evidence.subprocess,'check_output',return_value='merge tree'):
                pr_evidence.main('bind',env)
                env['KEY'] = output.read_text().strip().split('=')[1]
                item = dict(id=21, size_in_bytes=len(raw), digest='sha256:'+sha256(raw).hexdigest(),
                            workflow_run=dict(id=17,head_sha='head'),name=env['KEY'],expired=False)
                items.append(item)
                pr_evidence.main('resolve',env)
                self.assertTrue(output.read_text().endswith('id=21\n'))
                output.write_text('')
                for update in (dict(ACK='99'), dict(DIGEST='other'), dict(OUTCOME='cancelled'),
                               dict(KEY='stale'), dict(GITHUB_SHA='other')):
                    with self.assertRaises(ValueError):
                        pr_evidence.main('resolve',env | update)
                for wrong in ([],[item,item],[dict(item,expired=True)],[dict(item,digest='bad')],
                              [dict(item,workflow_run=dict(id=12,head_sha='head'))]):
                    items[:] = wrong
                    with self.assertRaises(ValueError):
                        pr_evidence.main('resolve',env)
                items[:] = [item]
                source.write_bytes(b'changed')
                with self.assertRaises(ValueError):
                    pr_evidence.main('resolve',env)
                self.assertEqual(output.read_text(),'')
