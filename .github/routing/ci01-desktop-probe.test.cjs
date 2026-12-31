const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const text = fs.readFileSync(path.join(__dirname,'../workflows/ci01-desktop-probe.yml'),'utf8')
const AsyncFunction = Object.getPrototypeOf(async function(){}).constructor
const scripts = text.split('          script: |\n').slice(1).map(block =>
  new AsyncFunction('github','context','core','process','require',block.split('\n      - ')[0]))

function fixture() {
  const sha='a'.repeat(40)
  const env={RUNNER_ENVIRONMENT:'self-hosted',RUNNER_NAME:'windows-ci-01',RUNNER_OS:'Windows',
    RUNNER_ARCH:'X64',SystemRoot:'C:\\Windows',GITHUB_WORKSPACE:'C:\\fixture',GH_TOKEN:'sensitive'}
  const context={runId:42,sha,repo:{owner:'Mostorm-Labs',repo:'axiom'},payload:{sender:{id:136231429}}}
  const state={permitted:true,main:sha,calls:0,info:[],errors:[],removed:false,
    output:'probe=complete result=zero cleanup=removed',
    job:{name:'Probe unsigned desktop stages',status:'in_progress',run_id:42,run_attempt:1,head_sha:sha,
      runner_id:464,runner_name:env.RUNNER_NAME,runner_group_id:3,runner_group_name:'windows-build-signing',
      labels:['self-hosted','Windows','X64','build','windows-ci-01']}}
  const github={rest:{actions:{},repos:{
    getBranch:async()=>({data:{protected:true,commit:{sha:state.main}}}),
    getCollaboratorPermissionLevel:async()=>({data:{permission:state.permitted?'admin':'write',user:{id:136231429}}})
  }},paginate:async()=>[state.job]}
  const core={setFailed:s=>state.errors.push(s),info:s=>state.info.push(s)}
  const load=id=>({
    'node:path':path.win32,
    'node:fs':{existsSync:()=>false,rmSync:()=>{state.removed=true},lstatSync:()=>undefined},
    'node:child_process':{execFileSync:()=>sha,spawnSync:(_,args,options)=>{
      state.calls++
      assert.equal(options.env.GH_TOKEN,undefined)
      return {status:0,stdout:'sensitive\n'+state.output}
    }}
  }[id])
  return {state,run:i=>scripts[i](github,context,core,{env},load)}
}

test('only protected manual main can use the CI-01 lock and one fixed command', async()=>{
  assert.match(text,/on:\n  workflow_dispatch:/)
  assert.match(text,/group: axiom-ci01\n  cancel-in-progress: false/)
  for(const token of ['github.ref_protected','github.run_attempt == 1','inputs.reviewed_sha == github.sha',
    'github.workflow_sha == github.sha','github.actor_id','github.triggering_actor == github.actor'])
    assert.ok(text.includes(token))
  assert.doesNotMatch(text,/pull_request|schedule:|secrets\.|: write|upload-artifact|sign\.ps1/)
  for(const mutate of [s=>s.main='other',s=>s.permitted=false,s=>s.job.runner_id=1,
    s=>s.job.runner_group_id=4,s=>s.job.run_attempt=2,s=>s.job.status='completed']){
    const f=fixture()
    mutate(f.state)
    await f.run(0)
    assert.deepEqual(f.state.errors,['desktop_probe_not_admitted'])
  }
  const f=fixture()
  for (let i=0; i<3; i++) await f.run(i)
  assert.deepEqual(f.state.errors,[])
  assert.equal(f.state.calls,1)
  assert.equal(f.state.removed,true)
  assert.deepEqual(f.state.info,[f.state.output,'checkout=removed'])
})

test('stale main, unconfirmed cleanup, early exit or arbitrary text never pass',async()=>{
  for(const output of ['probe=cmd result=one cleanup=removed','probe=complete result=zero cleanup=unconfirmed','sensitive']){
    const f=fixture()
    f.state.output=output
    await f.run(1)
    assert.equal(f.state.errors.length,1)
    assert.ok(!f.state.info.join().includes('sensitive'))
  }
  const f=fixture()
  f.state.main='stale'
  await f.run(1)
  assert.equal(f.state.calls,0)
  assert.equal(f.state.errors.length,1)
})
