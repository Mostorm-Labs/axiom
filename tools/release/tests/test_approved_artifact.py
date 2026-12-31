"""Offline producer, operator and delivery checks. The only ZIPs are test fixtures."""
import hashlib
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from tools.release import approved_artifact as files, exchange, promote, trusted_run


class ApprovedArtifact(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.out = self.root/'output'
        self.env = dict(GITHUB_OUTPUT=str(self.out), RUNNER_TEMP=str(self.root),
                        RUNNER_ENVIRONMENT='github-hosted', RUNNER_OS='Linux', RUNNER_ARCH='X64',
                        GITHUB_REF='refs/tags/v2.12.7-rc.5', GITHUB_SHA='a'*40, GITHUB_RUN_ID='42',
                        GITHUB_RUN_NUMBER='263', GITHUB_RUN_ATTEMPT='1', GITHUB_EVENT_NAME='push',
                        GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY=exchange.REPO,
                        GITHUB_REF_PROTECTED='true', GITHUB_JOB='protocol-candidate',
                        GITHUB_WORKFLOW_REF=exchange.REPO+'/.github/workflows/sdk-preview-release.yml@refs/tags/v2.12.7-rc.5')
        self.source = self.root/'source'
        self.source.mkdir()
        for extra in ('.npmrc','signing.pfx','private.input','source.ps1'):
            (self.source/extra).write_bytes(b'excluded fixture')
        self.identity = dict(run=42,attempt=1,build=263,sha='a'*40,ref=self.env['GITHUB_REF'])

    def stage(self, role):
        digests = {}
        for name in files.filenames(role,'2.12.7'):
            path = self.source/name
            path.write_bytes(('approved '+name).encode())
            digests[name] = exchange.digest(path)
        context = exchange._binding(role,digests,self.identity)
        target = self.root/role
        target.mkdir()
        self.out.unlink(missing_ok=True)
        files.stage(context,self.source,target)
        header,*members,end = self.out.read_text().splitlines()
        self.assertEqual((header,end),('approved_files<<END_FILES','END_FILES'))
        self.assertEqual({Path(p).name for p in members},{'binding.json', *digests})
        payload = io.BytesIO()
        with zipfile.ZipFile(payload,'w') as archive:
            for path in members:
                archive.write(path, Path(path).name)
        self.assertNotIn(b'excluded fixture',payload.getvalue())
        return context, payload.getvalue()

    def test_direct_files_across_hosts_promotion_and_same_batch_recovery(self):
        entries, uploads = {}, {}
        with patch.dict(os.environ,self.env,clear=True), patch.object(exchange,'install',side_effect=AssertionError), \
                patch.object(exchange,'transform',side_effect=AssertionError):
            for role in ('web','apple','windows','protocol','metadata'):
                context, raw = self.stage(role)
                def read_only(args, *, stdout, stderr, check):
                    stdout.write(raw)
                digest = hashlib.sha256(raw).hexdigest()
                with patch.object(promote.subprocess,'run',side_effect=read_only):
                    promote.verify_packet(dict(id=7,digest='sha256:'+digest),context)
                entries[role] = context['digests'], '7:'+digest
                uploads[role] = raw
            def fetch(ctx, receipt, dest):
                dest.write_bytes(uploads[ctx['role']])
                self.assertEqual(receipt,'7:'+exchange.digest(dest))
            os.environ.update(GITHUB_RUN_NUMBER='999', GITHUB_RUN_ID='555', GITHUB_JOB='resume',
                              GITHUB_REF='refs/tags/v2.12.7', GITHUB_RUN_ATTEMPT='2')
            with patch.object(exchange,'automatic_recovery',return_value=self.identity) as admission, \
                    patch.object(exchange,'fetch',side_effect=fetch):
                for attempt in ('formal','resume'):
                    target = self.root/attempt
                    target.mkdir()
                    exchange.restore(entries,target)
                    for digests,_ in entries.values():
                        for name, expected in digests.items():
                            self.assertEqual(exchange.digest(target/name),expected)
                self.assertEqual(admission.call_count,2)

    def test_reject_unknown_files_mixed_run_links_and_tampering(self):
        with patch.dict(os.environ,self.env,clear=True):
            context, raw = self.stage('protocol')
            for field, wrong in [('build','999'),('attempt',2),('sha','f'*40),('run','555'),
                                 ('tag','refs/tags/v2.12.7-rc.6'),('role','web')]:
                with self.subTest(field=field), zipfile.ZipFile(io.BytesIO(raw)) as z, self.assertRaises(ValueError):
                    files.verify(z,context | {field:wrong})
            for extra in ('signing.pfx','.npmrc','private.input','source.ps1','../other','sealed.age'):
                altered = context | {'digests':context['digests'] | {extra:'a'*64}}
                with self.assertRaises(ValueError):
                    files.stage(altered,self.source,self.root)
            for kind in ('extra','digest','link','missing'):
                data = io.BytesIO()
                with zipfile.ZipFile(data,'w') as z:
                    z.writestr('binding.json',files.binding(context))
                    if kind == 'extra':
                        z.writestr('signing.pfx',b'unexpected')
                    entry = zipfile.ZipInfo('candidate.tgz')
                    if kind == 'link':
                        entry.external_attr = 0o120777 << 16
                    if kind != 'missing':
                        z.writestr(entry,b'bad' if kind=='digest' else (self.source/'candidate.tgz').read_bytes())
                with self.subTest(kind=kind), zipfile.ZipFile(data) as z, self.assertRaises(ValueError):
                    files.verify(z,context)

    def test_protocol_uses_only_successful_step_output(self):
        self.env.update(GITHUB_WORKFLOW_SHA='a'*40, CONTROL_SHA='b'*40, RUNNER_NAME='runner',
                        GITHUB_ACTOR='actor', GITHUB_TRIGGERING_ACTOR='actor', GITHUB_ACTOR_ID='55',
                        CONTROL_REF=exchange.REPO+'/.github/workflows/sdk-execute.yml@refs/heads/main',
                        AXIOM_AUTO_PRODUCER='true', GITHUB_EVENT_PATH=str(self.root/'event'), GH_TOKEN='fixture')
        Path(self.env['GITHUB_EVENT_PATH']).write_text(json.dumps(dict(deleted=False,forced=False)))
        with patch.dict(os.environ,self.env,clear=True), patch.object(trusted_run,'admit',return_value=self.identity) as admit, \
                patch.object(exchange,'install',side_effect=AssertionError):
            trusted_run.main('protocol',os.environ)
            del os.environ['GH_TOKEN']
            os.environ['AXIOM_HANDOFF_PROOF'] = dict(line.split('=',1) for line in self.out.read_text().splitlines())['handoff_proof']
            package = self.source/'candidate.tgz'
            package.write_bytes(b'public protocol fixture')
            digests = {package.name:exchange.digest(package)}
            exchange.seal('protocol',digests,self.source)
            self.assertEqual(admit.call_count,1)
            self.assertTrue((self.root/'sealed-42/approved/candidate.tgz').is_file())
            os.environ['GITHUB_RUN_ID'] = '43'
            with self.assertRaisesRegex(ValueError, 'handoff-proof'):
                exchange.seal('protocol',digests,self.source)
            self.assertFalse((self.root/'sealed-43').exists())
