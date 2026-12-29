"""Exercise trusted continuation using only mocked authorities."""
import re
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch
from tools.release import continuation as c


class Continuation(unittest.TestCase):
    def setUp(self):
        self.args = SimpleNamespace(pr=12, head='a'*40, base='b'*40, tag='v9.8.7', reviewed='c'*40,
                                    tested='d'*40, checks=33, create_for=None)
        self.pr = dict(number=12, base=dict(sha=self.args.base, ref='main', repo=dict(id=1306396623)),
                       head=dict(sha=self.args.head, ref='release/v9.8.7', repo=dict(id=1306396623)),
                       title='Axiom SDK v9.8.7', draft=False, merged=True, merge_commit_sha='e'*40)
        self.enterContext(patch.object(c, 'api', return_value=self.pr))
        self.enterContext(patch.object(c, 'fetch'))
        self.enterContext(patch.object(c, 'evidence', return_value=(self.args.base, self.pr)))
        self.pin = self.enterContext(patch.object(c, 'configure'))
        self.sign = self.enterContext(patch.object(c, 'signed_message', return_value='fixture'))
        self.push = self.enterContext(patch.object(c, 'create_tag'))

    def test_route_fails_closed_before_web_and_release(self):
        workflow = Path('.github/workflows/sdk-execute.yml').read_text()
        for section in ('credentials', 'publish'):
            job = workflow.split('\n  ' + section + ':\n')[1]
            job = re.split(r'\n  [a-z-]+:\n', job)[0]
            self.assertIn("vars.MOSAPI_ENABLED == 'true' && vars.MOSAPI_PRODUCT_ID == '659' && github.ref_protected", job)
            self.assertIn('run: test "$ROUTED" = true', job)

    def test_wait_then_release(self):
        with patch.object(c, 'api', side_effect=[dict(self.pr, merged=False, state='open'), self.pr]), \
                patch.object(c.time, 'sleep'):
            c.resume(self.args)
        self.pin.assert_called_once()
        self.sign.assert_called_once()
        self.push.assert_called_once()

    def test_ordinary_or_stale_pr_and_missing_authority(self):
        for changes in [dict(title='CI'), dict(number=13), dict(head=dict(self.pr['head'], sha='f'*40))]:
            with patch.dict(self.pr, changes), self.assertRaises(ValueError):
                c.resume(self.args)
        self.pin.side_effect = ValueError
        with self.assertRaises(ValueError):
            c.resume(self.args)
        self.sign.assert_not_called()
        self.push.assert_not_called()


class Assets(unittest.TestCase):
    def test_partial_reentry_and_conflict(self):
        from tools.release import release_assets as a
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for name in ('a.zip', 'b.zip'):
                (root / name).write_bytes(b'packet')
            state = dict(draft=True, id=23, assets=[])
            expected = a.inventory(root)
            state['assets'].append(expected['a.zip'])
            writes = []
            def write(*args):
                writes.append(args[0])
                if args[0] == 'upload':
                    state['assets'].append(expected['b.zip'])
                    raise TimeoutError
                state['draft'] = False
            with patch.dict(c.os.environ, GITHUB_REF_NAME='v9.8.7'), patch.object(a, 'verify_draft'), \
                    patch.object(a, 'read', return_value=state), patch.object(a, 'write', side_effect=write):
                for _ in range(2):
                    a.complete(root, expected)
                self.assertEqual(writes, ['upload', 'edit'])
                state['assets'][0] = dict(state['assets'][0], digest='changed')
                with self.assertRaises(ValueError):
                    a.complete(root, expected)

    def test_lost_write_never_resends(self):
        from tools.release import release_assets as a
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / 'a.zip').write_bytes(b'packet')
            with patch.object(a, 'read', return_value=dict(draft=True, id=23, assets=[])), \
                    patch.object(a, 'write', side_effect=TimeoutError) as write:
                for _ in range(2):
                    with self.assertRaises(ValueError):
                        a.complete(root, a.inventory(root))
                write.assert_called_once()


class TagCreation(unittest.TestCase):
    def test_create_only_and_lost_response(self):
        obj = dict(tag='v9.8.7', message='fixture', object=dict(sha='a'*40), sha='b'*40)
        for last in [dict(object=dict(sha='b'*40)), dict(object=dict(sha='c'*40))]:
            with patch.object(c, 'api', side_effect=[obj, {}, last]) as api:
                if last['object']['sha'] == obj['sha']:
                    c.create_tag(obj['tag'], 'a'*40, 'fixture')
                else:
                    with self.assertRaises(ValueError):
                        c.create_tag(obj['tag'], 'a'*40, 'fixture')
                self.assertEqual([call.args[0] for call in api.call_args_list],
                                 ['git/tags', 'git/refs', 'git/ref/tags/v9.8.7'])
        with patch.object(c, 'api', side_effect=[obj, TimeoutError]) as api, self.assertRaises(TimeoutError):
            c.create_tag(obj['tag'], 'a'*40, 'fixture')
        self.assertEqual(api.call_count, 2)

    def test_unapproved_workflow_change(self):
        def git(*args):
            if args[0] == 'cat-file':
                return b'{"version":"9.8.6"}'
            if '.github' in args:
                return b'.github/workflows/pr-gate.yml'
            return b''
        with patch.object(c, 'git', side_effect=git), self.assertRaises(ValueError):
            c.check_workflows('base', 'tip', 'v9.8.7')

    def test_rotate_formal_release_only(self):
        previous = 'AXIOM_XFER_21012_' + 'A' * 32
        current = 'AXIOM_XFER_2110_' + 'B' * 32
        old, new = 'refs/tags/v2.10.12', 'refs/tags/v2.11.0'
        source = f"\njobs:\n  source:\n    if: github.ref != '{old}'\n"
        recovery = (f"\n  recover-246:\n    if: github.ref == '{old}'\n"
                    f"    environment: axiom-release-21012\n    slot: secrets.{previous}\n")

        optional = f"      {previous}:\n        required: false\n"

        def execute(slot, ref, suffix):
            return (f"      {slot}:\n        required: true\n"
                    + (optional if slot != previous else '') + source + "  regression-proof:\n  publish:\n"
                    f"    if: github.ref == '{ref}' && github.ref_protected\n"
                    f"    environment: axiom-release-{suffix}\n    slot: {slot}\n" + recovery)

        def files(slot, ref, suffix):
            return {'sdk-execute.yml': execute(slot, ref, suffix),
                    'sdk-preview-release.yml': slot, 'sdk-route.yml': ref,
                    'rn-execute.yml': 'axiom-transfer-' + suffix}

        version = b'{"version":"2.10.12"}'
        base = files(previous, old, '21012')
        tip = files(current, new, '2110')

        def git(*args):
            if args[0] == 'ls-tree':
                return b'100644 blob fixture'
            if args[0] == 'cat-file':
                ref, path = args[-1].split(':')
                if path == 'sdk/version.json':
                    return version
                return (base if ref == 'base' else tip)[Path(path).name].encode()
            return b''

        with patch.object(c, 'git', side_effect=git):
            c.check_workflows('base', 'tip', 'v2.11.0')
            candidate = tip['sdk-execute.yml']
            for before, after in [(optional, ''), (optional, optional * 2),
                                  (optional, optional.replace('false', 'true')),
                                  (optional, optional.replace(previous, previous + '_OTHER')),
                                  (optional, optional + '      OTHER:\n        required: false\n'),
                                  (source, source.replace(old, new)),
                                  (source, source + '    extra: secrets.' + previous + '\n'),
                                  (recovery, recovery.replace(old, new)),
                                  (recovery, recovery.replace(previous, current)),
                                  (recovery, recovery.replace('21012', '2110')),
                                  (new, old), ('axiom-release-2110', 'axiom-release-21012'),
                                  ('slot: ' + current, 'slot: ' + previous),
                                  (' && github.ref_protected', '')]:
                with self.subTest(before=before), patch.dict(tip, {
                        'sdk-execute.yml': candidate.replace(before, after)}), self.assertRaises(ValueError):
                    c.check_workflows('base', 'tip', 'v2.11.0')
            for path in ('sdk-preview-release.yml', 'sdk-route.yml', 'rn-execute.yml'):
                with patch.dict(tip, {path: base[path]}), self.assertRaises(ValueError):
                    c.check_workflows('base', 'tip', 'v2.11.0')

            with patch.dict(tip, {'sdk-preview-release.yml': current + '\n' + previous}), self.assertRaises(ValueError):
                c.check_workflows('base', 'tip', 'v2.11.0')

            # Subsequent releases retain only the original optional recovery declaration.
            version, base = b'{"version":"2.11.0"}', tip
            tip = files('AXIOM_XFER_2111_' + 'C' * 32, 'refs/tags/v2.11.1', '2111')
            c.check_workflows('base', 'tip', 'v2.11.1')
            candidate = tip['sdk-execute.yml']
            for replacement in ('', optional * 2, optional.replace(previous, current)):
                changed = candidate.replace(optional, replacement)
                with patch.dict(tip, {'sdk-execute.yml': changed}), self.assertRaises(ValueError):
                    c.check_workflows('base', 'tip', 'v2.11.1')
