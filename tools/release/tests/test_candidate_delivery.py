"""Offline release simulations. Git pushes target only a disposable bare repository."""
import copy
from dataclasses import replace
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from tools.release import (batch_manifest, candidate_binding, candidate_evidence, candidate_npm,
                           candidate_refs, candidate_run, candidate_state, promote, recovery_admission,
                           mosapi_auto, notification_recovery, registry_preflight, web_first, web_formal, web_notice)
from tools.release.tests import (test_auto_release, test_exchange, test_recovery_admission, test_tag_snapshot,
                                 test_web_first, test_web_notice)


def add_tag(paths, name, message, sha):
    oid = hashlib.sha1(name.encode()).hexdigest()
    paths['git/ref/tags/'+name] = dict(ref='refs/tags/'+name, object=dict(type='tag',sha=oid))
    paths['git/tags/'+oid] = dict(sha=oid, tag=name, message=message+'\n', object=dict(type='commit', sha=sha))


def decide(paths, name, sha, promoted=None):
    scope, version, _ = candidate_binding.parse_candidate(name)
    selected = candidate_state.State(version, scope, name, sha, 'candidate')
    add_tag(paths, name, selected.encode(), sha)
    add_tag(paths, candidate_refs.slot(selected), selected.encode(), sha)
    if promoted:
        final, _ = candidate_state.promote(selected, promoted)
        add_tag(paths, candidate_refs.slot(final), final.encode(), sha)
        add_tag(paths, candidate_refs.public_name(name), promoted.annotation(), sha)
    for prefix in ('v'+version, 'web-v'+version):
        paths['git/matching-refs/tags/'+prefix] = [
            paths['git/ref/tags/'+tag] for tag in (name, prefix)
            if tag.startswith(prefix) and (tag == name or promoted and prefix == candidate_refs.public_name(name))]


def hosted(run, name, steps, number):
    return dict(id=number, name=name, status='completed', conclusion='success', run_id=run['id'],
                run_attempt=run['run_attempt'], head_sha=run['head_sha'], runner_id=56,
                runner_group_name='GitHub Actions', labels=['ubuntu-24.04'],
                steps=[dict(name=s, number=i, status='completed', conclusion='success') for i,s in enumerate(steps,1)])


class CandidateDelivery(unittest.TestCase):
    def setUp(self):
        fixture = test_recovery_admission.RecoveryAdmissionTests()
        fixture.setUp()
        self.paths, self.event = fixture.paths, fixture.event
        self.paths['branches/main']['protected'] = True
        self.sha = self.event['sha']

    def api(self, path):
        return copy.deepcopy(self.paths[path])

    def candidate(self, web, ordinal=1, *, body=None):
        name = ('web-' if web else '')+'v3.1.0-rc.'+str(ordinal)
        scope = 'web' if web else 'full'
        run = self.paths['actions/runs/42/attempts/1']
        run.update(head_branch=name, conclusion='success')
        self.paths['actions/runs/42'] = run
        self.paths['actions/workflows/sdk-preview-release.yml/runs?event=push&head_sha='+self.sha+
                   '&per_page=100&page=1'] = dict(total_count=1, workflow_runs=[run])
        listing = self.paths['actions/runs/42/attempts/1/jobs?per_page=100&page=1']
        if web:
            jobs = [hosted(run, 'web-candidate / Admit Web candidate', ['Verify Web candidate'], 80),
                    hosted(run, 'web-candidate / semantic / semantic-codec / hosted-linux',
                           ['Verify descriptors, codec, CTest and differential evidence'], 81),
                    hosted(run, candidate_run.WEB_JOB, candidate_run.WEB_STEPS, 82)]
            roles = ['npm']
        else:
            jobs = listing['jobs']
            producer = next(j for j in jobs if j['name']=='sdk / Build and verify web')
            labels = [s['name'] for s in producer['steps']]
            labels[-1:-1] = ['Seal original Web tarball','Retain encrypted Web tarball',
                             'Remove original Web tarball staging']
            producer.update(hosted(run,producer['name'],labels,producer['id']))
            self.paths[f"check-runs/{producer['id']}/annotations?per_page=100"] = [
                {'message':'Verified Web candidate SHA256 '+'a'*64}]
            jobs.extend([hosted(run, 'sdk / Verify same-run release evidence (shadow)',
                                ['Verify same-run results without publication credentials'],80),
                         hosted(run, 'sdk / auto-ready', [],81),
                         hosted(run, 'sdk / auto-release-sentinel',['Require verified production and cleanup'],82)])
            roles = ['web','windows','apple','metadata','protocol','npm']
        jobs.append(hosted(run,'Require verified candidate',['Check candidate result'],83))
        listing.update(total_count=len(jobs),jobs=jobs)
        value = candidate_binding.Binding(name,scope,'3.1.0',self.sha,42,1,250,'0'*64)
        record = dict(repository_id=1306396623,run=42,attempt=1,sha=self.sha,ref='refs/tags/'+name,
                      build=250,digests={key:'f'*64 for key in candidate_evidence.expected_assets(value)})
        if body is not None:
            record['changelist'] = body
        raw = (json.dumps(record,sort_keys=True,separators=(',',':'))+'\n').encode()
        value = replace(value,manifest_sha256=hashlib.sha256(raw).hexdigest())
        archive = io.BytesIO()
        with zipfile.ZipFile(archive,'w') as z:
            z.writestr(batch_manifest.NAME,raw)
        self.zip = archive.getvalue()
        artifacts = []
        for i,item in enumerate([batch_manifest.artifact_name(1)] + ['axiom-42-1-'+role for role in roles], 1):
            meta = dict(id=i, name=item, expired=False, digest='sha256:'+hashlib.sha256(self.zip).hexdigest(),
                        workflow_run=dict(id=42,head_sha=self.sha,repository_id=1306396623,head_repository_id=1306396623))
            self.paths['actions/artifacts/'+str(i)] = meta
            artifacts.append(meta)
        self.paths['actions/runs/42/artifacts?per_page=100&page=1'] = dict(total_count=len(artifacts),artifacts=artifacts)
        decide(self.paths,name,self.sha)
        return value, jobs

    def inspect(self, value, promoted=False):
        packets = []
        result, files, receipts = candidate_run.inspect(self.api,lambda _:self.zip,value.candidate,self.sha,
            promotion=value if promoted else None, verify_packet=lambda meta, expected=None:packets.append(meta['name']))
        self.assertEqual(value,result)
        self.assertEqual(set(files),candidate_evidence.expected_assets(value))
        self.assertEqual(set(receipts),{'npm'} if value.scope=='web' else
                         {'web','windows','apple','metadata','protocol','npm'})
        self.assertEqual(set(packets),{'axiom-42-1-'+role for role in receipts})

    def test_operator_checks_all_direct_roles_including_protocol_receipt(self):
        value, jobs = self.candidate(False)
        web = next(j for j in jobs if j['name']=='sdk / Build and verify web')
        for step in web['steps']:
            if step['name'] == 'Seal original Web tarball':
                step['name'] = 'Verify original Web tarball'
            if step['name'] == 'Retain encrypted Web tarball':
                step['name'] = 'Retain verified Web tarball'
        protocol = next(j for j in jobs if j['name']=='sdk / protocol-candidate')
        meta = self.paths['actions/artifacts/6']
        self.assertEqual(meta['name'],'axiom-42-1-protocol')
        notes = [{'message':'Verified protocol SHA256 '+'e'*64},
                 {'message':'Verified protocol packet 6:'+meta['digest'][7:]}]
        self.paths[f"check-runs/{protocol['id']}/annotations?per_page=100"] = notes
        checked = {}
        def verify(item, expected):
            self.assertEqual((expected['run'], expected['attempt'], expected['build']),('42',1,'250'))
            checked[expected['role']] = expected['digests']
        candidate_run.inspect(self.api, lambda _:self.zip, value.candidate, self.sha, verify_packet=verify)
        self.assertEqual(set(checked), {'apple','web','windows','protocol','npm','metadata'})
        self.assertEqual(checked['protocol'],{'candidate.tgz':'e'*64})
        self.assertEqual(checked['npm'],{'mostorm-axiom-3.1.0.tgz':'a'*64})
        notes[1]['message'] = 'Verified protocol packet 6:'+'0'*64
        with self.assertRaises(ValueError):
            candidate_run.inspect(self.api,lambda _:self.zip,value.candidate,self.sha,verify_packet=verify)

    def test_same_commit_retry_selects_exact_tag_run_and_original_build(self):
        value, _ = self.candidate(False, ordinal=2)
        prior = 'v3.1.0-rc.1'
        decide(self.paths,prior,self.sha)
        history = self.paths['actions/workflows/sdk-preview-release.yml/runs?event=push&head_sha='+
                             self.sha+'&per_page=100&page=1']
        earlier = dict(self.paths['actions/runs/42'],id=41,run_number=249,head_branch=prior,conclusion='failure')
        self.paths['actions/runs/41'] = earlier
        history.update(total_count=2,workflow_runs=[earlier,self.paths['actions/runs/42']])
        for promotion in (None,value):
            decide(self.paths,value.candidate,self.sha,promotion)
            self.paths['git/matching-refs/tags/v3.1.0'].append(self.paths['git/ref/tags/'+prior])
            self.inspect(value,promoted=promotion is not None)
            with self.assertRaises(ValueError):
                candidate_refs.selected(self.api,prior,self.sha)
        self.assertEqual(candidate_refs.promoted(self.api,'v3.1.0',self.sha),value)
        with self.assertRaises(ValueError):
            self.inspect(replace(value,run=41,build=249),True)

    def test_full_promotion_and_recovery_keep_the_candidate_build(self):
        value, jobs = self.candidate(False)
        self.inspect(value)
        with patch.dict(self.paths,{'check-runs/1/annotations?per_page=100':[]}), self.assertRaises(ValueError):
            self.inspect(value)
        decide(self.paths,value.candidate,self.sha,value)
        self.inspect(value,True)
        with self.assertRaises(ValueError):
            self.inspect(value)
        original = self.paths['actions/runs/43'].copy()
        self.paths['actions/runs/43'].update(head_branch='v3.1.0',event='push',run_number=971)
        event = dict(self.event,event='push',ref=self.event['tag_ref'],
                     workflow_ref=self.event['workflow_ref'].split('@')[0]+'@'+self.event['tag_ref'])
        identity,facts = recovery_admission.collect(event,api=self.api)
        self.assertEqual((identity['run'],identity['attempt'],identity['build'],identity['ref']),
                         (42,1,250,'refs/tags/'+value.candidate))
        self.assertTrue(all(item['build']==250 for item in facts.values()))
        self.paths['actions/runs/43'] = dict(original,run_number=972)
        self.assertEqual(recovery_admission.collect(self.event,api=self.api)[0],identity)
        for job in jobs:
            with self.subTest(job=job['name']), patch.dict(job,conclusion='skipped'), self.assertRaises(ValueError):
                self.inspect(value,True)
        with patch.dict(self.paths['actions/runs/42'],run_number=971), self.assertRaises(ValueError):
            recovery_admission.collect(self.event,api=self.api)

    @patch.object(web_notice.changelist, 'at', return_value=None)
    def test_web_only_promotion_and_independent_notification_recovery(self, historical):
        value,jobs = self.candidate(True)
        self.inspect(value)
        for step in jobs[2]['steps']:
            with patch.dict(step,conclusion='skipped'), self.assertRaises(ValueError):
                self.inspect(value)
        with patch.dict(self.paths['actions/artifacts/2'],expired=True), self.assertRaises(ValueError):
            self.inspect(value)
        # Historical Web batches need no additional producer annotation.
        with patch.object(self,'zip',self.zip+b'changed'), self.assertRaises(ValueError):
            self.inspect(value)
        decide(self.paths,value.candidate,self.sha,value)
        self.inspect(value,True)
        publisher = self.paths['actions/runs/43']
        publisher.update(head_branch='web-v3.1.0',event='push',run_number=971,path='.github/workflows/web-delivery.yml')
        job = hosted(publisher,'Publish Web candidate',['Publish and read back original Web package',
                                                       'Remove Web delivery staging'],101)
        self.paths['actions/runs/43/attempts/1/jobs?per_page=100&page=1'].update(jobs=[job])
        identity = web_notice.publication('43',self.api,recovery=False)
        self.assertEqual(identity,dict(run=42,sha=self.sha,version='3.1.0',build=250))
        message = web_notice.message(identity)
        for part in ('构建号 250','/runs/42','@mostorm/axiom@3.1.0'):
            self.assertIn(part,message)
        publisher.update(status='completed',conclusion='failure')
        recovered = web_notice.publication('43',self.api,recovery=True)
        historical.assert_called_with(self.sha, '3.1.0', 'web', historical=True)
        store = test_web_notice.Store()
        sent = []
        self.assertEqual(web_notice.deliver(identity,store,'notify',lambda:sent.append(message)),'sent')
        self.assertEqual(web_notice.deliver(recovered,store,'notify',lambda:sent.append(message)),'already-sent')
        self.assertEqual(sent,[message])
        with patch.dict(job,conclusion='failure'), self.assertRaises(ValueError):
            web_notice.publication('43',self.api,recovery=True)
        with patch.dict(self.paths['actions/runs/42'],run_number=972), self.assertRaises(ValueError):
            web_notice.publication('43',self.api,recovery=True)

    def test_promoted_web_notes_are_verified_after_artifact_expiry(self):
        body = '**新增**\n- Web 画布支持调整笔宽。'
        value, jobs = self.candidate(True, body=body)
        decide(self.paths, value.candidate, self.sha, value)
        self.inspect(value, True)
        publisher = self.paths['actions/runs/43']
        publisher.update(head_branch='web-v3.1.0', event='push', run_number=971, path='.github/workflows/web-delivery.yml')
        job = hosted(publisher, 'Publish Web candidate', ['Publish and read back original Web package',
                                                         'Remove Web delivery staging'], 101)
        self.paths['actions/runs/43/attempts/1/jobs?per_page=100&page=1'].update(jobs=[job])
        self.paths['check-runs/82/annotations?per_page=100'] = [{'message':'Verified Web candidate SHA256 '+'f'*64}]
        note = web_notice.changelist.Notes('web', '3.1.0', '3.0.0', 'b'*40, self.sha, body)
        with patch.object(web_notice.changelist, 'at', return_value=note) as original:
            identity = web_notice.publication('43', self.api, recovery=False, package_digest='f'*64)
            with self.assertRaises(ValueError):
                web_notice.publication('43', self.api, recovery=False, package_digest='e'*64)
            publisher.update(status='completed', conclusion='failure')
            self.paths['actions/artifacts/1']['expired'] = True
            recovered = web_notice.publication('43', self.api, recovery=True)
            self.assertEqual(identity, recovered)
            self.assertTrue(web_notice.message(recovered).endswith('\n\n'+body))
            self.assertNotIn('releases/tag/', web_notice.message(identity))
            original.assert_called_with(self.sha, '3.1.0', 'web', historical=True)
            self.assertEqual(web_notice.claim_context(identity), web_notice.claim_context(
                dict(sha=self.sha, run=42, version='3.1.0', build=250)))
            original.return_value = replace(note, body='**修复**\n- Web 其他批次。')
            with self.assertRaises(ValueError):
                web_notice.publication('43', self.api, recovery=True)

    def test_admission_never_consults_prior_version_pr(self):
        snapshot = test_tag_snapshot.TagSnapshot()
        snapshot.setUp()
        paths, event = snapshot.paths, snapshot.event
        name = 'v3.1.0-rc.1'
        event.update(ref='refs/tags/'+name,workflow_ref=event['workflow_ref']+'-rc.1')
        paths['actions/runs/8'].update(head_branch=name,status='in_progress')
        paths['actions/workflows/sdk-preview-release.yml/runs?head_sha='+event['sha']+
              '&per_page=100']['workflow_runs'][0].update(head_branch=name)
        for path in list(paths):
            if 'pulls' in path or 'pr-gate' in path:
                del paths[path]
        decide(paths,name,event['sha'])
        self.assertEqual(snapshot.run_snapshot(),dict(sha=event['sha'],version='3.1.0',candidate=name))
        with patch.dict(event,attempt=2), self.assertRaises(ValueError):
            snapshot.run_snapshot()
        with patch.dict(snapshot.fixture.args['package_status'],{'@mostorm/axiom@3.1.0':'occupied'}), self.assertRaises(ValueError):
            snapshot.run_snapshot()

    def test_atomic_slot_rejects_cross_scope_and_stale_promotion_without_partial_refs(self):
        with tempfile.TemporaryDirectory() as folder, patch.dict(os.environ, {
                'PATH':os.environ['PATH'],'HOME':folder,'GIT_CONFIG_NOSYSTEM':'1',
                'GIT_AUTHOR_NAME':'Fixture','GIT_AUTHOR_EMAIL':'fixture@example.invalid',
                'GIT_COMMITTER_NAME':'Fixture','GIT_COMMITTER_EMAIL':'fixture@example.invalid'},clear=True):
            root = Path(folder).resolve()
            remote = str(root/'remote.git')
            def git(*args):
                return subprocess.check_output(['git',*args],cwd=root,text=True).strip()
            git('init','-q','--bare',remote)
            git('init','-q')
            git('commit','-q','--allow-empty','-m','initial')
            first = git('rev-parse','HEAD')
            git('commit','-q','--allow-empty','-m','fix')
            second = git('rev-parse','HEAD')
            one,_ = candidate_state.next_candidate(None,'v3.1.0-rc.1',first)
            other,_ = candidate_state.next_candidate(None,'web-v3.1.0-rc.1',first)
            two,_ = candidate_state.next_candidate(one,'v3.1.0-rc.2',second,prior_failed=True)
            def candidate(state):
                promote.push_pair(remote,state.sha,state.candidate,state.encode(),state,cwd=root)
            def promote_one(state):
                value = candidate_binding.Binding(state.candidate,'full','3.1.0',state.sha,42,1,250,'f'*64)
                final,_ = candidate_state.promote(state,value)
                promote.push_pair(remote,state.sha,'v3.1.0',value.annotation(),final,cwd=root)
                return value
            candidate(one)
            with self.assertRaises(subprocess.CalledProcessError):
                candidate(other)
            candidate(two)
            with self.assertRaises(subprocess.CalledProcessError):
                promote_one(one)
            value = promote_one(two)
            tags = git('--git-dir',remote,'tag','--list').splitlines()
            self.assertEqual(set(tags),{'v3.1.0','v3.1.0-rc.1','v3.1.0-rc.2',
                'axiom-slot-3.1.0-1','axiom-slot-3.1.0-2','axiom-slot-3.1.0-3'})
            self.assertEqual(git('--git-dir',remote,'rev-parse','v3.1.0^{}'),second)
            annotation = git('--git-dir',remote,'cat-file','tag','v3.1.0').split('\n\n')[1]
            self.assertEqual(candidate_binding.parse_annotation(annotation),value)

    def test_web_bytes_survive_both_scopes_and_partial_publication(self):
        # Both scopes retain the tested package. Registry responses are local.
        path = os.environ['PATH']
        transfer = test_exchange.Exchange()
        transfer.setUp()
        self.addCleanup(transfer.doCleanups)
        keys = {k:v for k,v in os.environ.items() if k in (
            'AXIOM_RECIPIENT','AXIOM_SEALED_IDENTITY','AXIOM_EXPECTED_RECIPIENT','RUNNER_TEMP')}
        os.environ['PATH'] = path
        web = test_web_first.WebFirst()
        web.setUp()
        self.addCleanup(web.doCleanups)
        os.environ.update(keys)
        cli = web.root / '.deps/node/lib/node_modules/npm/bin/npm-cli.js'
        cli.parent.mkdir(parents=True)
        cli.touch()
        for scope in ('web','full'):
            root = web.root / scope
            root.mkdir()
            name = ('web-' if scope=='web' else '')+'v'+web.version+'-rc.1'
            os.environ.update(GITHUB_REF='refs/tags/'+name, GITHUB_REF_NAME=name,
                              GITHUB_JOB='web' if scope=='web' else 'build')
            os.environ['GITHUB_OUTPUT'] = str(root/'outputs')
            folder = root/'staging'
            if scope == 'web':
                web_first.prepare_package(web.archive,folder/'source',self.sha)
                web_first.command(folder,'npm','pack','./source','--offline','--ignore-scripts')
            with patch.object(web_formal,'DIRECTORY',folder), patch.object(web_first,'ARCHIVE',web.archive), \
                 patch.object(candidate_npm.changelist,'at',return_value=unittest.mock.Mock(body='**新增**\n- Web 支持缩放。')), \
                 patch.object(subprocess,'check_output',return_value=self.sha):
                candidate_npm.seal(os.environ)
            archive = folder/f'mostorm-axiom-{web.version}.tgz'
            files = {archive.name:hashlib.sha256(archive.read_bytes()).hexdigest()}
            staged = transfer.root/('npm-'+test_exchange.RUN)
            if scope == 'web':
                data = (staged/batch_manifest.NAME).read_bytes()
                self.assertEqual(json.loads(data)['changelist'], '**新增**\n- Web 支持缩放。')
                manifest = hashlib.sha256(data).hexdigest()
                (staged/batch_manifest.NAME).unlink()
            else:
                manifest = 'a'*64
            value = candidate_binding.Binding(name,scope,web.version,self.sha,int(test_exchange.RUN),1,123,manifest)
            staged.rename(transfer.root/('sealed-'+test_exchange.RUN))
            packet = transfer.upload('npm')
            self.assertIn(archive.read_bytes(), transfer.archives[packet.split(':')[0]])
            with self.assertRaises(ValueError):
                candidate_npm.restore(replace(value,build=971),files,packet,root)
            with self.assertRaises(ValueError):
                candidate_npm.restore(replace(value,attempt=2),files,packet,root)
            if scope=='full':
                restored = candidate_npm.restore(value,files,packet,root)
                self.assertEqual(restored.read_bytes(),archive.read_bytes())
                web_first.consume(root/'full',restored,folder/'source',dict(version=web.version,build='123'))
                continue
            self.assertEqual(candidate_evidence.verify_manifest(value,data,set(files)),files)
            decide(self.paths,name,self.sha,value)
            web.data[web.path][1]['dist-tags'] = {'latest':'2.3.0'}
            def deliver():
                web.stream = io.BytesIO(getattr(web,'raw',b''))
                with tempfile.TemporaryDirectory() as tmp:
                    candidate_npm.publish_web(value,files,packet,Path(tmp).resolve(),api=self.api)
            with patch.object(web_first,'ROOT',web.root), patch.object(candidate_npm.shutil,'which',return_value=str(cli)):
                with patch.object(web_first,'download',side_effect=ConnectionResetError), self.assertRaises(ConnectionResetError):
                    deliver()
                self.assertEqual(web.calls,1)
                self.assertEqual(web.raw,archive.read_bytes())
                deliver()
                self.assertEqual(web.calls,1)
                with patch.dict(web.entry,buildNumber=972), self.assertRaises(ValueError):
                    deliver()
                self.assertEqual(web.calls,1)

    def test_full_partial_registry_then_release_readback_mirror_and_notification(self):
        self.full_delivery(None)

    def test_original_changelist_survives_partial_delivery_mirror_and_retry(self):
        self.full_delivery('**新增**\n- Web 支持缩放。\n\n**修复**\n- Android 修复预览。')

    def full_delivery(self, body):
        value, jobs = self.candidate(False, body=body)
        fixture = test_auto_release.AutoReleaseTests()
        fixture.setUp()
        self.addCleanup(fixture.doCleanups)
        world = fixture.world
        world.identity['ref'] = 'refs/tags/'+value.candidate
        if body:
            world.identity['changelist'] = body
        for fact in world.facts.values():
            fact.update(ref=world.identity['ref'])
        world.manifest = batch_manifest.contents(world.identity,world.digests,set(world.digests))
        stream = io.BytesIO()
        with zipfile.ZipFile(stream,'w') as archive:
            archive.writestr(batch_manifest.NAME,world.manifest)
        world.archive = stream.getvalue()
        world.artifact['digest'] = 'sha256:'+hashlib.sha256(world.archive).hexdigest()
        value = replace(value,manifest_sha256=hashlib.sha256(world.manifest).hexdigest())
        decide(self.paths,value.candidate,self.sha,value)
        original_api = world.api
        def read(path):
            if path.startswith(('git/', 'collaborators/', 'check-runs/', 'actions/runs/43', 'branches/')):
                return self.api(path)
            if path == 'actions/runs/42/attempts/1' or 'attempts/1/jobs' in path:
                return self.api(path)
            if path == 'releases/tags/v3.1.0':
                return original_api('releases?per_page=100&page=1')[0]
            return original_api(path)
        world.api = read
        with self.assertRaises(RuntimeError):
            fixture.invoke('interrupted',fail_protocol=True)
        self.assertEqual(set(fixture.registry),{registry_preflight.WEB})
        self.assertFalse(world.present)
        self.assertEqual(fixture.invoke('resumed'),(10,value.manifest_sha256))
        operations = world.operations.copy()
        self.assertEqual(fixture.invoke('repeat'),(10,value.manifest_sha256))
        self.assertEqual(operations,world.operations)
        self.assertFalse(world.draft)
        release = read('releases/tags/v3.1.0')
        self.assertEqual(release['name'],'Axiom SDK 3.1.0.250')
        self.assertIn('/runs/42',release['body'])
        publisher = self.paths['actions/runs/43']
        publisher.update(status='completed',conclusion='success',event='push',head_branch='v3.1.0',run_number=971)
        self.paths['actions/runs/43/attempts/1'] = publisher
        job = hosted(publisher,'Resume same-batch publication',
                     ['Resume and read back the exact original batch','Remove recovery staging'],98)
        self.paths['actions/runs/43/attempts/1/jobs?per_page=100&page=1'].update(jobs=[job])
        self.paths['check-runs/98/annotations?per_page=100'] = [
            {'message':f'Verified recovered batch 42/1/{self.sha}/{value.manifest_sha256}/10'}]
        def mirror():
            return mosapi_auto.validate(source_run=42,source_attempt=1,publisher_run=43,publisher_attempt=1,
                api=read,artifact_bytes=lambda _:world.archive,asset_bytes=lambda _:world.manifest)
        identity, mirrored = mirror()
        self.assertEqual((identity['run'],identity['build'],mirrored['tag_name']),(42,250,'v3.1.0'))
        self.assertEqual(identity.get('changelist'), body)
        if body:
            self.assertTrue(mirrored['body'].startswith(body+'\n\n'))
            with patch.object(world, 'manifest', world.manifest+b' '), self.assertRaises(ValueError):
                mirror()
        publisher.update(conclusion='failure')
        with self.assertRaises(ValueError):
            mirror()
        def reconcile():
            return notification_recovery.publication_source(event=dict(publication_run=43,publication_attempt=1,
                operation='delivered'),identity=identity,digest=value.manifest_sha256,release_id=10,api=read)
        self.assertEqual(reconcile()['run'],43)
        with patch.dict(job,conclusion='failure'), self.assertRaises(ValueError):
            reconcile()

    def test_operator_resume_targets_only_the_failed_formal_push(self):
        value, _ = self.candidate(True)
        self.paths['actions/workflows/web-delivery.yml/runs?event=push&head_sha='+self.sha+
                   '&per_page=100&page=1'] = listing = dict(total_count=1, workflow_runs=[
            dict(id=43,head_branch='web-v3.1.0',head_sha=self.sha,status='completed',conclusion='failure',
                 event='push',path='.github/workflows/web-delivery.yml')])
        with patch.object(promote,'api',side_effect=self.api),patch.object(subprocess,'run') as rerun:
            entry = listing['workflow_runs'][0]
            for change in (dict(head_branch=value.candidate),dict(head_sha='f'*40),
                           dict(status='queued'),dict(conclusion='success')):
                with patch.dict(entry,change):
                    promote.resume(value)
            rerun.assert_not_called()
            promote.resume(value)
            rerun.assert_called_once_with(['gh','run','rerun','43','--repo','Mostorm-Labs/axiom'],check=True)
