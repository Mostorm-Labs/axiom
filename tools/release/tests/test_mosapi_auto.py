import copy
import hashlib
import io
import json
import os
import tempfile
import zipfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.release import mosapi_auto, mosapi_entry, publication_notice
from tools.release.tests import test_auto_github as fixture_auto


class AutomaticMosAPITests(unittest.TestCase):
    def setUp(self):
        self.fixture = fixture_auto.AutoGitHub()
        self.fixture.setUp()
        self.addCleanup(self.fixture.doCleanups)
        self.fixture.publish()
        self.world = self.fixture.world
        self.original = copy.deepcopy(self.world.fixture.run)
        self.original.update(status='completed', conclusion='success')
        self.publisher = dict(id=999, name=publication_notice.JOB, run_id=42, run_attempt=1,
            head_sha=self.world.identity['sha'], status='completed', conclusion='success', runner_id=123,
            steps=[dict(name=publication_notice.STEP, status='completed', conclusion='success')])
        self.jobs = copy.deepcopy(self.world.fixture.jobs) + [self.publisher]
        self.actor = dict(login='alice',id=555,type='User')
        self.extra = {
            'actions/runs/42/attempts/1':self.original,
            'actions/runs/42/attempts/1/jobs?per_page=100&page=1':{'total_count':len(self.jobs),'jobs':self.jobs},
            'collaborators/alice/permission':{'permission':'maintain','user':self.actor},
            'branches/main':{'commit':{'sha':self.world.identity['sha']}},
            'releases/tags/v3.1.0':self.world.api('releases?per_page=100&page=1')[0],
        }

    def api(self,path):
        if path in self.extra: return copy.deepcopy(self.extra[path])
        return self.world.api(path)

    def verify(self, **changes):
        args = dict(source_run=42,source_attempt=1,publisher_run=42,publisher_attempt=1,
                    api=self.api, artifact_bytes=lambda _:self.world.archive, asset_bytes=lambda _:self.world.manifest)
        with patch.object(mosapi_auto,'version_pr_evidence'):
            return mosapi_auto.validate(**(args | changes))

    def test_successful_publisher_and_exact_release_are_required(self):
        identity, release = self.verify()
        self.assertEqual((identity['run'], identity['attempt'], release['id']), (42,1,10))
        self.extra['actions/runs/42/attempts/1']['conclusion'] = 'failure'
        with self.assertRaises(ValueError): self.verify()
        self.extra['actions/runs/42/attempts/1']['conclusion'] = 'success'
        self.publisher['steps'][0]['conclusion'] = 'failure'
        with self.assertRaises(ValueError): self.verify()
        self.publisher['steps'][0]['conclusion'] = 'success'
        self.world.tag_sha = 'f'*40
        with self.assertRaises(ValueError): self.verify()

    def test_wrong_actor_or_incomplete_regression_never_qualifies(self):
        self.extra['collaborators/alice/permission']['permission']='write'
        with self.assertRaises(ValueError): self.verify()
        self.extra['collaborators/alice/permission']['permission']='maintain'
        self.jobs[0]['run_attempt'] = 2
        with self.assertRaises(ValueError): self.verify()
        self.jobs[0]['run_attempt'] = 1
        with patch.object(mosapi_auto,'version_pr_evidence',side_effect=ValueError('unverified PR')):
            with self.assertRaises(ValueError):
                mosapi_auto.validate(source_run=42,source_attempt=1,publisher_run=42,publisher_attempt=1,
                    api=self.api, artifact_bytes=lambda _:self.world.archive, asset_bytes=lambda _:self.world.manifest)

    def test_recovery_publisher_requires_matching_original_annotation(self):
        sha=self.world.identity['sha']
        digest=hashlib.sha256(self.world.manifest).hexdigest()
        self.original['conclusion']='failure'
        recovery=dict(id=43,run_attempt=2,status='completed',conclusion='success',event='workflow_dispatch',
            path='.github/workflows/release-recovery.yml',head_branch='main',head_sha=sha,
            repository={'id':1306396623},head_repository={'id':1306396623},actor=self.actor,triggering_actor=self.actor)
        job=dict(id=1000,name='Resume same-batch publication',run_id=43,run_attempt=2,head_sha=sha,
            status='completed',conclusion='success',runner_id=123,
            steps=[dict(name='Resume and read back the exact original batch',status='completed',conclusion='success')])
        note=f'Verified recovered batch 42/1/{sha}/{digest}/10'
        self.extra['actions/runs/43/attempts/2']=recovery
        self.extra['actions/runs/43/attempts/2/jobs?per_page=100&page=1']={'total_count':1,'jobs':[job]}
        self.extra['check-runs/1000/annotations?per_page=100']=[{'message':note}]
        self.assertEqual(self.verify(publisher_run=43,publisher_attempt=2)[0]['run'],42)
        event = dict(MOSAPI_ENABLED='true',GITHUB_EVENT_NAME='workflow_run',SOURCE_RUN='43',SOURCE_ATTEMPT='2',
                     SOURCE_PATH='.github/workflows/release-recovery.yml')
        self.assertEqual(mosapi_entry.select(event,self.api),('automatic','v3.1.0'))
        self.extra['check-runs/1000/annotations?per_page=100'][0]['message']=note.replace('42/1/','42/2/')
        with self.assertRaises(ValueError): self.verify(publisher_run=43,publisher_attempt=2)
        self.extra['check-runs/1000/annotations?per_page=100'][0]['message']=note
        job['conclusion']='failure'
        with self.assertRaises(ValueError): self.verify(publisher_run=43,publisher_attempt=2)

    def test_selection_skips_disabled_failed_and_nonpublication_runs(self):
        base=dict(MOSAPI_ENABLED='true',GITHUB_EVENT_NAME='workflow_run',SOURCE_RUN='42',SOURCE_ATTEMPT='1',
                  SOURCE_PATH='.github/workflows/sdk-preview-release.yml')
        self.assertEqual(mosapi_entry.select(base,self.api),('automatic','v3.1.0'))
        self.assertEqual(mosapi_entry.select(base | {'MOSAPI_ENABLED':'false'},lambda _:self.fail('unexpected read')),('skip',''))
        self.publisher['conclusion']='failure'
        self.assertEqual(mosapi_entry.select(base,self.api),('skip',''))
        self.publisher['conclusion']='success'
        self.original['conclusion']='failure'
        self.assertEqual(mosapi_entry.select(base,self.api),('skip',''))
        with self.assertRaises(ValueError): mosapi_entry.select(base | {'SOURCE_PATH':'other'},self.api)

    def test_historical_selection_is_preserved_without_false_automatic_delivery(self):
        base=dict(MOSAPI_ENABLED='true',GITHUB_EVENT_NAME='workflow_run',SOURCE_RUN='42',SOURCE_ATTEMPT='1',
                  SOURCE_PATH='.github/workflows/sdk-preview-release.yml')
        self.publisher['conclusion']='skipped'
        self.jobs.append(dict(id=1001,name='sdk / publish',conclusion='success'))
        self.extra['actions/runs/42/attempts/1/jobs?per_page=100&page=1']['total_count']=len(self.jobs)
        self.assertEqual(mosapi_entry.select(base,self.api),('legacy','v3.1.0'))
        self.publisher['conclusion']='failure'
        self.assertEqual(mosapi_entry.select(base,self.api),('skip',''))

    def test_manual_automatic_retry_requires_all_four_exact_ids(self):
        base=dict(MOSAPI_ENABLED='true',GITHUB_EVENT_NAME='workflow_dispatch',TAG='v3.1.0')
        self.assertEqual(mosapi_entry.select(base,self.api),('legacy','v3.1.0'))
        with self.assertRaises(ValueError): mosapi_entry.select(base | {'ORIGINAL_RUN':'42'},self.api)
        ready=base | dict(ORIGINAL_RUN='42', ORIGINAL_ATTEMPT='1', PUBLISHER_RUN='43', PUBLISHER_ATTEMPT='2')
        self.assertEqual(mosapi_entry.select(ready,self.api),('automatic','v3.1.0'))
        with self.assertRaises(ValueError): mosapi_entry.select(ready | {'TAG':'refs/heads/main'},self.api)

    def test_manual_controller_requires_maintainer_and_exact_main_workflow(self):
        sha=self.world.identity['sha']
        env=dict(GITHUB_REPOSITORY='Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID='1306396623',
                 GITHUB_REF='refs/heads/main',GITHUB_WORKFLOW_REF='Mostorm-Labs/axiom/.github/workflows/sdk-mosapi.yml@refs/heads/main',
                 GITHUB_WORKFLOW_SHA=sha,GITHUB_SHA=sha,GITHUB_RUN_ID='51',GITHUB_RUN_ATTEMPT='2',
                 GITHUB_EVENT_NAME='workflow_dispatch',GITHUB_ACTOR='alice',GITHUB_ACTOR_ID='555',GITHUB_TRIGGERING_ACTOR='alice',
                 GITHUB_JOB='deliver-auto',RUNNER_ENVIRONMENT='github-hosted',RUNNER_OS='Linux',RUNNER_ARCH='X64',RUNNER_NAME='Hosted runner')
        run=dict(id=51,run_attempt=2,path='.github/workflows/sdk-mosapi.yml',event='workflow_dispatch',
                 head_branch='main',head_sha=sha,status='in_progress',repository={'id':1306396623},
                 head_repository={'id':1306396623},actor=self.actor,triggering_actor=self.actor)
        self.extra['actions/runs/51/attempts/2']=run
        job=dict(id=90,name='Deliver verified MosAPI batch',status='in_progress',run_id=51,run_attempt=2,head_sha=sha,
                 runner_id=20,runner_name='Hosted runner',runner_group_name='GitHub Actions',labels=['ubuntu-24.04'])
        self.extra['actions/runs/51/attempts/2/jobs?per_page=100&page=1']={'total_count':1,'jobs':[job]}
        mosapi_auto.controller(env,self.api)
        bob={'id':777,'login':'bob','type':'User'}
        run['triggering_actor']=bob
        self.extra['collaborators/bob/permission']={'user':bob,'permission':'maintain'}
        mosapi_auto.controller(env | {'GITHUB_TRIGGERING_ACTOR':'bob'},self.api)
        self.extra['collaborators/bob/permission']['permission']='write'
        with self.assertRaises(ValueError): mosapi_auto.controller(env | {'GITHUB_TRIGGERING_ACTOR':'bob'},self.api)
        for change in ({'GITHUB_REF':'refs/heads/feature'},{'GITHUB_WORKFLOW_SHA':'f'*40},
                       {'GITHUB_REPOSITORY_ID':'1'}):
            with self.assertRaises(ValueError): mosapi_auto.controller(env | change,self.api)

    def test_verified_original_flows_to_mirror_staging_without_external_io(self):
        from tools.release import batch_manifest, github_read, package_inventory
        world, fx = self.world, self.fixture
        contents={name:('synthetic '+name).encode() for name in package_inventory.EXPECTED}
        sums={name:hashlib.sha256(data).hexdigest() for name,data in contents.items()}
        contents['release.json']=json.dumps(dict(format='axiom-consumer-release-v1',source_revision=world.identity['sha'],
            version='3.1.0',buildNumber=250,sdk_version='3.1.0.250',assets=sums)).encode()
        contents['SHA256SUMS']=''.join(value+'  '+name+'\n' for name,value in sums.items()).encode()
        fx.files=world.files=contents
        world.digests={name:hashlib.sha256(data).hexdigest() for name,data in contents.items()}
        world.manifest=batch_manifest.contents(world.identity,world.digests,set(contents))
        buffer=io.BytesIO()
        with zipfile.ZipFile(buffer,'w') as archive: archive.writestr(batch_manifest.NAME,world.manifest)
        world.archive=buffer.getvalue()
        world.artifact['digest']='sha256:'+hashlib.sha256(world.archive).hexdigest()
        world.present=False;world.draft=True;world.assets=[];world.operations=[]
        fx.publish(directory='valid')
        release=world.api('releases?per_page=100&page=1')[0]
        release['published_at']='2026-01-01T00:00:00Z'
        self.extra['releases/tags/v3.1.0']=release
        name='axiom-release-mosapi'
        self.extra['environments/'+name]={'name':name,'can_admins_bypass':False,
            'deployment_branch_policy':{'protected_branches':False,'custom_branch_policies':True},
            'protection_rules':[{'type':'branch_policy'}]}
        self.extra['environments/'+name+'/deployment-branch-policies?per_page=100']={'total_count':1,
            'branch_policies':[{'name':'main','type':'branch'}]}
        sha=world.identity['sha']
        self.extra['actions/runs/51/attempts/1']=dict(id=51,run_attempt=1,path='.github/workflows/sdk-mosapi.yml',
            event='workflow_run',head_branch='main',head_sha=sha,status='in_progress',
            repository={'id':1306396623},head_repository={'id':1306396623})
        job=dict(id=90,name='Deliver verified MosAPI batch',status='in_progress',run_id=51,run_attempt=1,head_sha=sha,
                 runner_id=20,runner_name='Hosted runner',runner_group_name='GitHub Actions',labels=['ubuntu-24.04'])
        self.extra['actions/runs/51/attempts/1/jobs?per_page=100&page=1']={'total_count':1,'jobs':[job]}
        owner=self
        class Reader:
            def __init__(self, token): self.token=token
            def api(self,path): return owner.api(path)
            def artifact(self,_): return world.archive
            def asset(self,_): return world.manifest
        def download(args, *, check):
            self.assertNotIn('MOSAPI_TOKEN',os.environ)
            target=Path(args[args.index('--dir')+1])
            for name in mosapi_auto.mosapi.FILES: (target/name).write_bytes(contents[name])
        with tempfile.TemporaryDirectory() as tmp:
            env=dict(MOSAPI_ENABLED='true',GITHUB_REPOSITORY='Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID='1306396623',
                GITHUB_REF='refs/heads/main',GITHUB_WORKFLOW_REF='Mostorm-Labs/axiom/.github/workflows/sdk-mosapi.yml@refs/heads/main',
                GITHUB_WORKFLOW_SHA=sha,GITHUB_SHA=sha,GITHUB_RUN_ID='51',GITHUB_RUN_ATTEMPT='1',
                GITHUB_EVENT_NAME='workflow_run',GH_TOKEN='synthetic',SOURCE_PATH='.github/workflows/sdk-preview-release.yml',
                SOURCE_RUN='42',SOURCE_ATTEMPT='1',TAG='',RUNNER_TEMP=tmp,GITHUB_OUTPUT=tmp+'/outputs',
                GITHUB_JOB='deliver-auto',RUNNER_ENVIRONMENT='github-hosted',RUNNER_OS='Linux',RUNNER_ARCH='X64',RUNNER_NAME='Hosted runner')
            with patch.dict(os.environ,env,clear=True),patch.object(github_read,'GitHubRead',Reader), \
                    patch.object(mosapi_auto,'version_pr_evidence'),patch.object(mosapi_auto.subprocess,'run',side_effect=download):
                mosapi_auto.main(os.environ)
            self.assertEqual((Path(tmp)/'mosapi/tag').read_text(),'v3.1.0')
            self.assertIn('automatic=true',(Path(tmp)/'outputs').read_text())

    def test_workflow_is_optional_and_token_is_only_after_proof(self):
        root=Path(__file__).resolve().parents[3]
        workflow=(root/'.github/workflows/sdk-mosapi.yml').read_text()
        auto=workflow.split('  deliver-auto:\n',1)[1].split('  deliver:\n',1)[0]
        self.assertIn('environment: axiom-release-mosapi',auto)
        self.assertLess(auto.index('python3 -m tools.release.mosapi_auto'),auto.index('secrets.MOSAPI_TOKEN'))
        self.assertIn("vars.MOSAPI_ENABLED == 'true'",workflow)
        self.assertNotIn('WECOM_ROBOTS_KEY',auto)
        self.assertIn('Recover verified release batch',workflow)
        self.assertNotIn('contents: write',auto)


if __name__=='__main__': unittest.main()
