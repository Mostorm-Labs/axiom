"""Exercise both automatic events with real disposable Git, synthetic APIs and original ZIPs."""
import contextlib
import copy
import io
import json
import os
from pathlib import Path
import subprocess
import unittest
from unittest.mock import patch

from tools.ci import changelist, impact, test_impact, version_scope
from tools.release import (candidate_refs, candidate_state, hosted_promotion as hosted, promote,
                           promotion_check, registry_preflight, tag_admission, tag_authority)
from tools.release.tests import test_candidate_delivery as fixture, test_promotion_check

ROOT = Path(__file__).resolve().parents[3]
REPO = dict(id=hosted.RID, full_name=hosted.REPO, default_branch='main')
USER = dict(id=555, login='alice', type='User')
BODY = '**新增**\n- Web 支持缩放。'


def rules():
    def rule(i, types, bypass):
        return dict(id=i, source=hosted.REPO, source_type='Repository', target='tag', enforcement='active',
                    updated_at='2026-11-01T10:05:55.123Z', rules=[dict(type=t) for t in types],
                    bypass_actors=bypass, conditions=dict(ref_name=dict(include=sorted(tag_authority.PATTERNS), exclude=[])))
    return {'rulesets/10': rule(10, ['creation'], [tag_authority.ADMIN]),
            'rulesets/11': rule(11, ['update','deletion'], [])}


class PromotionPolicy(unittest.TestCase):
    def test_only_reviewed_policy_survives_metadata_redaction_and_rule_drift(self):
        data = rules()
        pin = tag_authority.snapshot(data.__getitem__, 555, 10, 11, review=True)
        for key in data:
            record = data[key]
            for field, value in (('bypass_actors', [{'actor_type':'Integration'}]), ('enforcement','disabled'),
                                 ('updated_at','2026-11-01T10:05:55.124Z'), ('rules', []),
                                 ('conditions', dict(ref_name=dict(include=['refs/tags/v*'], exclude=[])))):
                with patch.dict(record, {field:value}), self.assertRaises(ValueError):
                    tag_authority.authenticate(data.__getitem__, pin)
            del record['bypass_actors']
        with self.assertRaises(KeyError):
            tag_authority.snapshot(data.__getitem__, 555, 10, 11, review=True)
        self.assertEqual(tag_authority.authenticate(data.__getitem__, pin), 555)
        for invalid in ('', pin.replace('555/', '777/'), pin + '0'):
            with self.assertRaises(ValueError):
                tag_authority.authenticate(data.__getitem__, invalid)

    def test_real_workflow_keeps_the_only_writer_on_main(self):
        workflow = (ROOT/hosted.WORKFLOW).read_text()
        read, write = workflow.split('  promote:\n')
        for token in ('branches: [main]', 'paths: [sdk/version.json]', 'workflows: [Axiom SDK and demo release]',
                      'types: [completed]', "workflow_run.event == 'push'", "workflow_run.conclusion == 'success'",
                      'workflow_run.run_attempt == 1', 'github.ref_protected', 'github.sha == inputs.control'):
            self.assertIn(token, read)
        for forbidden in ('write', 'self-hosted', 'workflow_run.head_sha', 'pull_request:', 'macos-', 'secrets: inherit'):
            self.assertNotIn(forbidden, workflow)
        self.assertNotIn('secrets.', read)
        self.assertIn('ref: ' + '$' + '{{ github.sha }}', read)
        self.assertIn('with: *control', write)
        self.assertIn('environment: axiom-release-promote', write)
        self.assertEqual(write.count('secrets.AXIOM_TAG_PUSH_TOKEN'), 1)
        self.assertLess(write.index('hosted_promotion registry'), write.index('secrets.AXIOM_TAG_PUSH_TOKEN'))
        self.assertNotIn('NODE_AUTH_TOKEN', write.split('hosted_promotion registry')[1])
        for name in ('sdk-preview-release', 'release-recovery', 'web-delivery'):
            trigger = (ROOT/'.github/workflows'/f'{name}.yml').read_text().split('permissions:')[0]
            self.assertIn('  push:\n    tags:', trigger)
            self.assertEqual('-rc.' in trigger, name == 'sdk-preview-release')
        mirror = (ROOT/'.github/workflows/sdk-mosapi.yml').read_text()
        self.assertIn('Recover verified release batch]', mirror)
        self.assertIn("!contains(github.event.workflow_run.head_branch, '-rc.')", mirror)


class HostedChain(test_impact.Repository):
    def prepare(self, web, *, extra=None, note=True):
        self.remote = str(Path.cwd()/'.git'/'disposable.git')
        self.git('init', '--bare', '-q', self.remote)
        sources = {p:(ROOT/p).read_text() for p in version_scope.CANDIDATES | {'sdk/protocol/package.json'}}
        for path, data in sources.items():
            self.write(path, data)
        self.write('tools/ci/changelist.py', 'fixture data, never imported')
        self.base = self.commit()
        old = json.loads(sources[version_scope.VERSION])['version']
        mcp = json.loads(sources[version_scope.MCP+'package.json'])['version']
        for path in version_scope.CANDIDATES:
            self.write(path, version_scope.render(path, sources[path], (old,'3.1.0'), (mcp,mcp)))
        scope = 'web' if web else 'full'
        if note:
            self.write(changelist.path('3.1.0'), changelist.Notes(scope,'3.1.0',old,self.base,self.base,BODY).encode().decode())
        if extra:
            self.write(extra, 'mixed change')
        self.head = self.commit()
        count = len(self.git('diff', '--name-only', self.base, self.head).splitlines())
        self.tree = self.git('rev-parse', self.head+'^{tree}')
        parents = ['-p', self.base, '-p', self.head]
        self.sha = self.git('commit-tree', self.tree, *parents, '-m', 'merged')
        self.tested = self.git('commit-tree', self.tree, *parents, '-m', 'tested')
        self.git('checkout', '--detach', '-q', self.sha)
        self.batch = test_promotion_check.HostedPromotion()
        self.batch.setup_batch(web, sha=self.sha, body=BODY)
        self.data = self.batch.f.paths
        self.data.update(rules())
        self.data['collaborators/alice/permission'] = dict(permission='admin', user=USER)
        self.data['releases?per_page=100&page=1'] = []
        self.pr = self.data['pulls/7'] = dict(number=7, state='closed', merged=True, draft=False,
            merged_at='2026-12-02T00:00:00Z', merged_by=USER, merge_commit_sha=self.sha, changed_files=count,
            base=dict(repo=REPO, ref='main', sha=self.base), head=dict(repo=REPO, ref='arbitrary', sha=self.head))
        self.data['commits/'+self.sha+'/pulls?per_page=100'] = [dict(number=7)]
        self.data['pulls/7/reviews?per_page=100'] = []
        for commit in (self.sha, self.tested):
            self.data['git/commits/'+commit] = dict(sha=commit, parents=[dict(sha=s) for s in (self.base,self.head)],
                                                  tree=dict(sha=self.tree), verification=dict(verified=True))
        self.gate = dict(id=99, run_number=11, run_attempt=1, head_sha=self.head, path='.github/workflows/pr-gate.yml',
            event='pull_request', repository=REPO, head_repository=REPO, status='completed', conclusion='success',
            updated_at='2026-12-01T00:00:00Z', display_title=f'verify #7 main {self.base} {self.tested} {count} linux')
        history = f'actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha={self.head}&per_page=100'
        self.data[history] = dict(total_count=1,workflow_runs=[self.gate])
        jobs = [fixture.hosted(self.gate, name, [label], i) for i,(name,label) in enumerate([
            ('classify','Retain comparison for this attempt'), ('identity','Validate synchronized SDK version'),
            ('pr-gate','Validate selected jobs')], 1)]
        self.data['actions/runs/99/attempts/1/jobs?per_page=100'] = dict(total_count=3, jobs=jobs)
        self.env = dict(GITHUB_REPOSITORY=hosted.REPO, GITHUB_REPOSITORY_ID=str(hosted.RID),
            GITHUB_WORKFLOW_REF=hosted.REPO+'/'+hosted.WORKFLOW+'@refs/heads/main', GITHUB_WORKFLOW_SHA=self.sha,
            GITHUB_SHA=self.sha, GITHUB_REF_PROTECTED='true', GITHUB_REF='refs/heads/main', GITHUB_ACTOR='alice',
            GITHUB_TRIGGERING_ACTOR='alice', GITHUB_ACTOR_ID='555', GITHUB_RUN_ATTEMPT='1', GITHUB_RUN_ID='501',
            GITHUB_EVENT_PATH='.git/event.json', GITHUB_EVENT_NAME='push', RUNNER_ENVIRONMENT='github-hosted',
            RUNNER_OS='Linux', RUNNER_ARCH='X64', MOSAPI_ENABLED='true', MOSAPI_PRODUCT_ID='659',
            AXIOM_RELEASE_RECIPIENT='age1'+'a'*58, AXIOM_TAG_AUTHORITY=tag_authority.snapshot(self.api,555,10,11,review=True))
        self.push = dict(repository=REPO, ref='refs/heads/main', after=self.sha, before=self.base, sender=USER,
                         created=False, deleted=False, forced=False)
        Path(self.env['GITHUB_EVENT_PATH']).write_text(json.dumps(self.push))
        self.batch.run.update(event='push',status='in_progress',conclusion=None,actor=USER,triggering_actor=USER)
        for name in ('sdk-preview-release.yml', 'release-recovery.yml','web-delivery.yml',
                     promotion_check.WORKFLOW, 'sdk-mosapi.yml'):
            self.data['actions/workflows/'+name] = dict(path='.github/workflows/'+name,state='active')
        for name in (*tag_admission.FIXED_ENVIRONMENTS, tag_admission.TAG_ENVIRONMENT, 'axiom-release-mosapi'):
            main_only = name in ('axiom-release-mosapi',tag_admission.TAG_ENVIRONMENT)
            entries = [] if main_only else [dict(name='v*',type='tag')]
            if main_only or name in ('axiom-release-publish','axiom-release-notify'):
                entries.append(dict(name='main',type='branch'))
            if web and name in ('axiom-release-publish','axiom-release-notify','axiom-release-preflight'):
                entries.append(dict(name='web-v*',type='tag'))
            self.data['environments/'+name] = dict(name=name,can_admins_bypass=False,protection_rules=[dict(type='branch_policy')],
                deployment_branch_policy=dict(protected_branches=False,custom_branch_policies=True))
            self.data['environments/'+name+'/deployment-branch-policies?per_page=100'] = dict(
                total_count=len(entries),branch_policies=entries)
        self.source = self.data['actions/runs/42']
        self.source.update(actor=USER,triggering_actor=USER)
        if not web:
            jobs = self.data['actions/runs/42/attempts/1/jobs?per_page=100&page=1']
            admission, = [j for j in jobs['jobs'] if j['name'] == 'shadow-admission / admission']
            admission.update(runner_group_name='GitHub Actions',labels=['ubuntu-24.04'])
        self.formal = candidate_refs.public_name(self.source['head_branch'])
        workflow = promote.delivery_workflow(scope)
        publisher = dict(self.source,id=43,head_branch=self.formal,path='.github/workflows/'+workflow)
        self.data[f'actions/workflows/{workflow}/runs?event=push&head_sha={self.sha}&per_page=100&page=1'] = dict(
            total_count=1,workflow_runs=[publisher])
        self.job = fixture.hosted(publisher, 'Publish Web candidate' if web else 'Resume same-batch publication', [], 90)
        self.data['actions/runs/43/attempts/1/jobs?per_page=100&page=1'] = dict(total_count=1,jobs=[self.job])
        self.available = {registry_preflight.WEB+'@3.1.0':'available'}
        if not web:
            self.available[registry_preflight.PROTOCOL+'@3.1.0'] = 'available'
        self.baseline = (old,self.base)

    def api(self, path):
        if path.startswith('git/matching-refs/tags/'):
            prefix = path.removeprefix('git/matching-refs/tags/')
            return [dict(ref='refs/tags/'+t) for t in self.git('--git-dir', self.remote,'tag','-l',prefix+'*').splitlines()]
        if path.startswith('git/ref/tags/'):
            name = path.removeprefix('git/ref/tags/')
            oid = self.git('--git-dir', self.remote, 'rev-parse','refs/tags/'+name)
            return dict(ref='refs/tags/'+name,object=dict(type='tag',sha=oid))
        if path.startswith('git/tags/'):
            oid = path.rsplit('/',1)[1]
            fields, message = self.git('--git-dir', self.remote,'cat-file','tag',oid).split('\n\n')
            lines = fields.splitlines()
            return dict(sha=oid,tag=lines[2][4:],message=message,object=dict(type='commit',sha=lines[0][7:]))
        return copy.deepcopy(self.data[path])

    def write_tags(self):
        # A local absolute path is the only push destination, even on hosted CI.
        self.assertTrue(Path(self.remote).is_absolute())
        with patch.object(promote,'REMOTE',self.remote), patch.object(hosted,'push_user',return_value=USER), \
                patch.object(hosted.github_read,'GitHubRead') as reader:
            reader.return_value.api.side_effect = self.api
            return hosted.create(self.env,self.api,self.batch.blobs.__getitem__,'synthetic')

    def verify(self):
        return hosted.authorize(self.env, self.api, self.batch.blobs.__getitem__, verify=True)

    def registry(self):
        coordinates = registry_preflight.coordinates_at
        with patch.dict(os.environ, {}), patch.object(hosted.changelist,'baseline',return_value=self.baseline), \
                patch.object(registry_preflight,'coordinates_at',side_effect=lambda sha:coordinates(sha,repository=Path.cwd())):
            with patch.object(registry_preflight,'check_auto',return_value=self.available) as check:
                hosted.registry(self.env,self.api)
                self.assertEqual({k+'@'+v for k,v in check.call_args.args[0].items()}, set(self.available))

    def start(self, web):
        self.prepare(web)
        state, value = self.verify()
        self.assertIsNone(value)
        self.env.update(CANDIDATE=state.candidate,REVISION=state.sha)
        self.registry()
        self.assertEqual(self.write_tags(),42)
        with self.assertRaises(ValueError):
            self.verify()  # duplicate merge
        self.batch.run.update(event='workflow_run')
        self.env.update(GITHUB_EVENT_NAME='workflow_run')
        self.event = dict(repository=REPO,action='completed',workflow_run=self.source)
        Path(self.env['GITHUB_EVENT_PATH']).write_text(json.dumps(self.event))
        return state

    def exercise(self, web):
        state = self.start(web)
        real = subprocess.run
        packets = []
        def download(cmd, **kwargs):
            if cmd[0] != 'gh':
                return real(cmd,**kwargs)
            self.assertEqual(cmd[1], 'api')
            number = int(cmd[-1].split('/')[-2])
            packets.append(number)
            kwargs['stdout'].write(self.batch.blobs[number])
        with contextlib.redirect_stdout(io.StringIO()) as out, patch.object(subprocess,'run',side_effect=download):
            selected, value = self.verify()
        self.assertEqual(state, selected)
        self.assertEqual(sorted(packets),sorted(set(self.batch.blobs)-{1}))
        message = out.getvalue().strip().removeprefix('::notice::')
        self.assertTrue(message.startswith(promotion_check.PREFIX))
        self.batch.notes.append(dict(message=message, annotation_level='notice'))
        self.registry()
        with patch.object(promote,'verify_packet',side_effect=AssertionError('repeated archive verification')):
            self.assertEqual(self.write_tags(),43)
        self.assertEqual(candidate_refs.promoted(self.api,self.formal,self.sha), value)
        self.assertEqual((value.run,value.build,value.attempt), (42,250,1))
        with self.assertRaises(ValueError):
            self.verify()  # no second verification after promotion
        self.assertEqual(set(self.git('--git-dir',self.remote,'tag','-l').splitlines()),
            {self.formal, self.formal+'-rc.1','axiom-slot-3.1.0-1','axiom-slot-3.1.0-2'})
        return candidate_state.promote(state,value)[0]

    def test_merge_full_verify_formal_and_push_receipt(self):
        decision = self.exercise(False)
        with patch.dict(self.job,conclusion='skipped'), self.assertRaises(ValueError):
            promote.observe_push(self.api,decision,USER,sleep=lambda _:None)
        for key, replacement in (('actor',dict(id=1,login='other')),('head_branch','other'),('run_attempt',2),
                                 ('path','.github/workflows/web-delivery.yml'),('event','workflow_dispatch')):
            path = f'actions/workflows/release-recovery.yml/runs?event=push&head_sha={self.sha}&per_page=100&page=1'
            with patch.dict(self.data[path]['workflow_runs'][0], {key:replacement}), self.assertRaises(ValueError):
                promote.observe_push(self.api,decision,USER,sleep=lambda _:None)

    def test_merge_web_verify_formal_and_push_receipt(self):
        self.exercise(True)

    def test_failed_cancelled_foreign_and_stale_completed_events(self):
        self.start(True)
        for field,value in (('status','queued'), ('conclusion','cancelled'), ('conclusion','failure'),
                            ('event','workflow_dispatch'),('run_attempt',2),('id',10),('run_number',251),
                            ('path','other'), ('head_repository',dict(id=1)), ('head_branch','web-v3.1.0-rc.01')):
            with self.subTest(field=field),self.assertRaises(ValueError):
                hosted.successful_candidate(dict(self.event,workflow_run=self.source|{field:value}), self.sha, USER, self.api)
        with patch.dict(self.source,conclusion='failure'), self.assertRaises(ValueError):
            self.verify()
        with self.assertRaises(ValueError):
            self.write_tags()  # receipt missing
        with patch.dict(self.available,{registry_preflight.WEB+'@3.1.0':'occupied'}),self.assertRaises(ValueError):
            self.registry()
        with patch.dict(self.data['environments/axiom-release-promote'],can_admins_bypass=True),self.assertRaises(ValueError):
            self.verify()
        self.assertEqual(self.git('--git-dir',self.remote,'tag','-l','web-v3.1.0'),'')

    def test_nonmerge_unmerged_fork_failed_gate_replay_and_wrong_control(self):
        self.prepare(False)
        for item, changes in ((self.pr,dict(merged=False, state='open',merge_commit_sha=self.base, changed_files=1)),
                              (self.pr['head'], dict(repo=dict(id=123))),
                              (self.gate, dict(conclusion='failure',status='queued',head_sha=self.base)),
                              (self.data['git/commits/'+self.tested]['tree'],dict(sha='f'*40)),
                              (self.env,dict(GITHUB_RUN_ATTEMPT='2', GITHUB_REF_PROTECTED='false',
                                             RUNNER_ENVIRONMENT='self-hosted',GITHUB_EVENT_NAME='workflow_dispatch')),
                              (self.data['branches/main']['commit'],dict(sha=self.head)),
                              (self.data['collaborators/alice/permission'],dict(permission='maintain'))):
            for field,value in changes.items():
                with self.subTest(field=field),patch.dict(item,{field:value}),self.assertRaises(ValueError):
                    self.verify()
        for change in (dict(before=self.head), dict(after=self.base), dict(forced=True),dict(deleted=True)):
            with self.assertRaises(ValueError):
                hosted.merged_candidate(self.push|change,self.sha,USER,self.api)
        with self.assertRaises(ValueError):
            hosted.merged_candidate(self.push|dict(after=self.head),self.head,USER,self.api)

    def test_mixed_change_is_ineligible_even_if_api_claims_green_static_checks(self):
        self.prepare(False,extra='runtime/extra.cpp')
        with self.assertRaises(ValueError):
            self.verify()

    def test_missing_note_rejected_before_dispatch_or_tags(self):
        self.prepare(False,note=False)
        with self.assertRaises(ValueError):
            impact.require_version_note(dict(ancestor=self.base,head=self.head,reasons=[dict(path='sdk/version.json')]))
        with self.assertRaises(ValueError):
            self.verify()
