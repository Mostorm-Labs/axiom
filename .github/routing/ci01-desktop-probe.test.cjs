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
    RUNNER_ARCH:'X64',ProgramData:'C:\\Data',GITHUB_WORKSPACE:'C:\\fixture',GH_TOKEN:'sensitive'}
  const context={runId:42,sha,repo:{owner:'Mostorm-Labs',repo:'axiom'},payload:{sender:{id:136231429}}}
  const state={permitted:true,main:sha,head:sha,info:[],errors:[],removed:[],reads:[],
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
    'node:crypto':require('node:crypto'),
    'node:fs':{existsSync:()=>false,rmSync:dir=>state.removed.push(dir),lstatSync:dir=>{
      state.reads.push(dir)
      if(dir===env.ProgramData) return {isDirectory:()=>true}
      if(dir==='C:\\fixture\\probe-42') return state.checkoutLeft
      const value = dir.endsWith('1e08191a54b65c7d807e396e5083adfd') ? state.previous : state.current
      if(value==='denied') throw Error('sensitive')
      return value && {isDirectory:()=>value==='present'}
    }},
    'node:child_process':{execFileSync:()=>state.head}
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
  assert.deepEqual(f.state.info,['admission=accepted','checkout=verified','previous_root=absent','root_after=absent','checkout=removed'])
  assert.doesNotMatch(text,/spawnSync|powershell\.exe|continue-on-error/)
  assert.equal(text.match(/unsigned-probe\.ps1/g).length,1)
  assert.match(text,/if: always\(\) && steps\.guard\.outcome == 'success'/)
})

test('stale main and wrong checkout are classified separately before PowerShell',async()=>{
  for(const field of ['main','head']){
    const f=fixture()
    f.state[field]='sensitive'
    await f.run(1)
    assert.deepEqual(f.state.info,[])
    assert.deepEqual(f.state.errors,['desktop_probe_invalid_'+(field==='main'?'main':'checkout')])
  }
})

test('independent observations never remove either root or accept uncertain current cleanup',async()=>{
  for(const current of [undefined,'present','link','denied']){
    const f=fixture()
    f.state.current=current
    f.state.previous='present'
    await f.run(2)
    const id=require('node:crypto').createHash('sha256').update('1306396623/42/1/'+'a'.repeat(40)).digest('hex').slice(0,32)
    assert.deepEqual(f.state.reads.filter(p=>p.includes('AxiomUI-')),[
      'C:\\Data\\AxiomUI-1e08191a54b65c7d807e396e5083adfd','C:\\Data\\AxiomUI-'+id])
    assert.deepEqual(f.state.removed,['C:\\fixture\\probe-42'])
    assert.deepEqual(f.state.info,['previous_root=present','root_after='+(!current?'absent':current==='present'?'present':'unknown'),'checkout=removed'])
    assert.deepEqual(f.state.errors,current?['workspace_cleanup_unconfirmed']:[])
  }
  const f=fixture()
  f.state.checkoutLeft=true
  f.state.previous='denied'
  await f.run(2)
  assert.deepEqual(f.state.info,['previous_root=unknown','root_after=absent'])
  assert.deepEqual(f.state.errors,['checkout_cleanup_unconfirmed'])
})
