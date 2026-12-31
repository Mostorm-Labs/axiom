const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const {spawnSync} = require('node:child_process')
const route = require('./main-route.cjs')
require('./main-mac-python.test.cjs')
const createdAt = '2026-01-01T00:00:00Z'
const run = {id:12, created_at:createdAt, head_sha:'a', head_branch:'main', event:'workflow_dispatch',display_title:'SDK regression 11',
  path:'.github/workflows/main-local-mac.yml', head_repository:{id:1306396623,full_name:'Mostorm-Labs/axiom'},
  actor:{login:'github-actions[bot]'}, triggering_actor:{login:'github-actions[bot]'}, run_attempt:1}
const job = {status:'completed', runner_name:'mac-ci-arm64-02', runner_id:490, conclusion:'success',
  runner_group_name:'default', runner_group_id:1, labels:['self-hosted','macOS','ARM64'],
  run_id:12, run_attempt:1, name:'verify', head_sha:'a', head_branch:'main'}
const gin = {...job, runner_name:'mac-ci-arm64-03-Gin', runner_id:666}
async function simulate(state, runs=[run], platform='mac') {
  let time = 0, cancelled = false
  const actions = {
    getWorkflowRun:async () => ({data:cancelled ? {...runs[0],status:'completed',conclusion:'cancelled'} : runs[0]}),
    listJobsForWorkflowRun:async () => ({data:{total_count:1,jobs:[{id:31,run_id:12,run_attempt:1,name:"verify",head_sha:"a",head_branch:"main",...state(cancelled)}]}}),
    cancelWorkflowRun:async request => {
      assert.equal(request.run_id,12)
      assert.equal(time,platform === 'mac' ? 300000 : 180000)
      cancelled = true
    }
  }
  return route({github:{rest:{actions},request:async()=>({data:{workflow_run_id:12}})},context:{repo:{}, sha:'a',runId:11,ref:'refs/tags/v1.2.3'}, createdAt,
    platform, policy:'local-first', core:{info(){}}, now:()=>time, sleep:async ms=>{time+=ms}})
}
test('accept only successful expected runner', async () => {
  for (const host of [job,gin]) assert.equal(await simulate(()=>host),'local')
  for (const change of [{runner_id:463},{conclusion:'failure'},{conclusion:'skipped'}])
    await assert.rejects(simulate(()=>({...job,...change})))
})
test('reject foreign revisions, parents and actors', async () => {
  await assert.rejects(simulate(()=>job,[{...run,head_sha:'b'}]),/Unexpected regression source/)
  await assert.rejects(simulate(()=>job,[{...run,display_title:'SDK regression 22'}]))
  await assert.rejects(simulate(()=>gin,[{...run,triggering_actor:{login:'other'}}]),/Unexpected regression source/)
  await assert.rejects(simulate(()=>gin,[{...run,head_repository:{...run.head_repository,id:2}}]),/Unexpected regression source/)
})
test('only a confirmed unassigned cancellation permits fallback', async () => {
  await assert.rejects(simulate(()=>({status:'completed',conclusion:'skipped',runner_id:0,steps:[]})))
  const queued={status:'queued',runner_id:0,steps:[]}
  const cancelled={status:'completed',conclusion:'cancelled',runner_id:0,steps:[]}
  assert.equal(await simulate(stop=>stop?cancelled:queued),'hosted')
  await assert.rejects(simulate(stop=>stop?{...cancelled,runner_id:490,runner_name:job.runner_name}:queued))
  assert.equal(await simulate(stop=>stop?gin:queued),'local')
  await assert.rejects(simulate(stop=>stop?{...cancelled,id:32}:queued),/replacement/)
  await assert.rejects(simulate(stop=>stop?{...cancelled,runner_group_id:1}:queued),/partial/)
  await assert.rejects(simulate(()=>queued))
  await assert.rejects(simulate(()=>cancelled))
})

// Exercise the exact script run before checkout, when no repository code is available.
const workflow = fs.readFileSync(path.join(__dirname,'../workflows/main-local-mac.yml'),'utf8')
const script = workflow.split('        id: identity\n')[1].split('          script: |\n')[1].split('      - id: source')[0]
const AsyncFunction = Object.getPrototypeOf(async function(){}).constructor
const preflight = new AsyncFunction('github','context','process','core','setTimeout',script)
async function verify(host, jobs=[host], overrides={}) {
  let id
  const env = {RUNNER_NAME:host.runner_name, RUNNER_ENVIRONMENT:'self-hosted',
    RUNNER_OS:'macOS', RUNNER_ARCH:'ARM64', ...overrides}
  const request = async (url, args) => {
    assert.equal(url,'GET /repos/{owner}/{repo}/actions/runs/{run_id}/attempts/{attempt_number}/jobs')
    assert.deepEqual(args,{owner:'Mostorm-Labs',repo:'axiom',run_id:12,attempt_number:1,per_page:2})
    return {data:{jobs,total_count:jobs.length}}
  }
  const core = {info(){},exportVariable(key,value) {
    assert.equal(key,'AXIOM_MAIN_MAC_ID')
    id = value
  }}
  await preflight({request},{repo:{owner:'Mostorm-Labs',repo:'axiom'},runId:12,sha:'a'},
    {env},core,fn=>fn())
  return id
}
test('main Mac preflight and controller require the same exact assignment', async () => {
  for (const host of [job,gin]) {
    assert.equal(await verify(host),String(host.runner_id))
    for (const change of [{runner_id:host === job ? 666 : 490},{runner_name:'other'},
      {runner_id:999},{runner_group_id:2},{runner_group_name:'different'},
      {run_id:13},{run_attempt:2},{name:'another'},{head_sha:'foreign'},{head_branch:'feature'}]) {
      const wrong = {...host,...change}
      await assert.rejects(verify(host,[wrong]),/Unexpected Mac assignment/)
      await assert.rejects(simulate(()=>wrong),/Unexpected/)
    }
  }
  await assert.rejects(verify(job,[gin]),/Unexpected Mac assignment/)
  await assert.rejects(verify(gin,[job,gin]),/Ambiguous/)
  await assert.rejects(verify(gin,[]),/Missing/)
  for (const change of [{RUNNER_OS:'Linux'},{RUNNER_ARCH:'X64'},{RUNNER_ENVIRONMENT:'github-hosted'},
    {RUNNER_NAME:'mac-ci-arm64-03-gin'}]) await assert.rejects(verify(gin,[gin],change),/Unexpected Mac/)
  await assert.rejects(simulate(()=>({...gin,labels:['self-hosted','macOS']})),/Unexpected/)
  let poll = 0
  await assert.rejects(simulate(()=>poll++ ? job : {...gin,status:'in_progress'}),/Unexpected/)
})
test('main Mac proof cannot be reused for PR, release or RN', () => {
  const workflowRef = name => 'Mostorm-Labs/axiom/.github/workflows/' + name + '.yml@refs/heads/main'
  function allowed(host, changes={}) {
    const env = {RUNNER_NAME:host.runner_name,RUNNER_OS:'macOS',RUNNER_ARCH:'ARM64',
      RUNNER_ENVIRONMENT:'self-hosted', AXIOM_MAIN_MAC_ID:String(host.runner_id),
      GITHUB_WORKFLOW_REF:workflowRef('main-local-mac'), GITHUB_REPOSITORY:'Mostorm-Labs/axiom',
      GITHUB_REPOSITORY_ID:'1306396623',GITHUB_EVENT_NAME:'workflow_dispatch',GITHUB_REF:'refs/heads/main',
      GITHUB_ACTOR:'github-actions[bot]',GITHUB_TRIGGERING_ACTOR:'github-actions[bot]',GITHUB_JOB:'verify',
      GITHUB_RUN_ATTEMPT:'1',AXIOM_BUILD_NUMBER:'0',FULL_CI:'false',DELIVER:'false',WEB_PREVIEW:'false',
      ...changes}
    return spawnSync('/bin/bash',[path.join(__dirname,'mac-identity.sh')],{env}).status === 0
  }
  for (const host of [job,gin]) {
    assert.ok(allowed(host))
    for (const wrong of [{AXIOM_MAIN_MAC_ID:host === job ? '666' : '490'},{AXIOM_MAIN_MAC_ID:''},
      {GITHUB_EVENT_NAME:'pull_request'},{GITHUB_REF:'refs/tags/v1'},{GITHUB_TRIGGERING_ACTOR:'other'},
      {GITHUB_RUN_ATTEMPT:'2'},{GITHUB_REPOSITORY_ID:'123'},{RUNNER_ARCH:'X64'},
      {AXIOM_BUILD_NUMBER:'1'},{DELIVER:'true'},{FULL_CI:'true'},{WEB_PREVIEW:'true'}])
      assert.equal(allowed(host,wrong),false)
  }
  for (const ref of ['sdk-preview-release','rn-sdk-release','pr-gate','other']) {
    assert.equal(allowed(gin,{GITHUB_WORKFLOW_REF:workflowRef(ref)}),false)
  }
  for (const ref of ['sdk-preview-release','rn-sdk-release'])
    assert.equal(allowed(job,{GITHUB_WORKFLOW_REF:workflowRef(ref),AXIOM_MAIN_MAC_ID:undefined}),false)
  for (const name of ['mac-checkout.sh','mac-tools.sh'])
    assert.ok(fs.readFileSync(path.join(__dirname,name),'utf8').includes('bash "${BASH_SOURCE[0]%/*}/mac-identity.sh"'))
  assert.match(workflow,/if: always\(\) && steps\.identity\.outcome == 'success' && runner\.environment == 'self-hosted'/)
})

const readWorkflow = file => fs.readFileSync(path.join(__dirname,'../workflows/'+file+'.yml'),'utf8')
function githubScript(file, marker) {
  const code = readWorkflow(file).split(marker)[1].split('          script: |\n')[1].split(/\n(?= {0,10}\S)/)[0]
  return new AsyncFunction('github','context','process',code)
}
const sha = 'a'.repeat(40)
const ref = 'refs/tags/v1.2.3'
const candidate = {runId:11, ref, sha, actor:'luckievan', eventName:'push',
  payload:{repository:{id:1306396623}},repo:{owner:'Mostorm-Labs',repo:'axiom'}}
const env = {GITHUB_RUN_ATTEMPT:'1',CONTROL:sha,GITHUB_TRIGGERING_ACTOR:'luckievan',
  GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+ref}
function mockGit(revision=sha, releases=[]) {
  return {rest:{repos:{getCommit:async()=>({data:{sha:revision}})}},
    paginate:{async *iterator(){yield {data:releases}}}}
}
test('release admission checks both tag and manual source before fan-out', async()=>{
  const admit = githubScript('main-regression','  admit:\n')
  const manual = {...candidate,eventName:'workflow_dispatch',
    payload:{...candidate.payload,inputs:{publish_release:'true',reviewed_sha:sha}}}
  for (const event of [candidate,manual]) {
    await admit(mockGit(),event,{env})
    for (const change of [{GITHUB_RUN_ATTEMPT:'2'},{CONTROL:'other'},{GITHUB_WORKFLOW_REF:'rn'}])
      await assert.rejects(admit(mockGit(),event,{env:{...env,...change}}))
    await assert.rejects(admit(mockGit('moved'),event,{env}))
    await assert.rejects(admit(mockGit(sha,[{tag_name:'v1.2.3'}]),event,{env}))
  }
  for (const inputs of [{},{publish_release:'false',reviewed_sha:sha},{publish_release:'true',reviewed_sha:'old'}])
    await assert.rejects(admit(mockGit(),{...manual,payload:{...manual.payload,inputs}},{env}))
})
test('owner proof rejects a foreign run, retry, missing result and tag drift',async()=>{
  const verifyProof = githubScript('sdk-execute','  regression-proof:\n')
  const proof = {...env,FORMAL:'true',RESULT:'success',PROOF:'common:11:1:'+sha+':'+ref}
  await verifyProof(mockGit(),candidate,{env:proof})
  await verifyProof({},candidate,{env:{FORMAL:'false',RESULT:'skipped'}})
  for (const change of [{RESULT:'cancelled'},{RESULT:'failure'},{RESULT:'skipped'},{PROOF:''},
    {GITHUB_RUN_ATTEMPT:'2'},{PROOF:'11:1:'+sha+':'+ref},{PROOF:'common:12:1:'+sha+':'+ref},{PROOF:'common:11:1:other:'+ref}])
    await assert.rejects(verifyProof(mockGit(),candidate,{env:{...proof,...change}}))
  await assert.rejects(verifyProof(mockGit('moved'),candidate,{env:proof}))
})
test('both children require their own live authorized parent before checkout',async()=>{
  for (const platform of ['mac','win']) {
    const validate = githubScript('main-local-'+platform,'Verify active SDK regression')
    const parent = {...run,id:11,repository:{id:1306396623},head_branch:'v1.2.3',head_sha:sha,
      event:'push',status:'in_progress',actor:{login:'luckievan'},triggering_actor:{login:'luckievan'},
      path:'.github/workflows/sdk-preview-release.yml'}
    const jobs = [{name:'sdk / identity',conclusion:'success'},
      {name:'sdk / full-regression / route_'+platform,status:'in_progress'}]
    const api = mockGit()
    api.rest.actions = {getWorkflowRun:async()=>({data:parent}),listJobsForWorkflowRun:async()=>({data:{jobs}})}
    const ctx = {...candidate,payload:{inputs:{parent:'11',tag:'v1.2.3',revision:sha}}}
    await validate(api,ctx,{})
    parent.status='cancelled'
    await assert.rejects(validate(api,ctx,{}))
    parent.status='in_progress'
    jobs.pop()
    await assert.rejects(validate(api,ctx,{}))
  }
})
test('explicit hosted bypass and ambiguous dispatch never cause a second POST',async()=>{
  let count = 0
  const args = {platform:'mac',context:candidate,github:{rest:{},request:async()=>{
    count++
    throw Error('ambiguous')
  }}}
  assert.equal(await route({...args,policy:'hosted'}),'hosted')
  assert.equal(count,0)
  await assert.rejects(route({...args,policy:'local-first'}),/ambiguous/)
  assert.equal(count,1)
})
test('Windows checks use their own child, deadline and attempt', async()=>{
  const win = [{...run,path:'.github/workflows/main-local-win.yml'}]
  const local = {...job,runner_id:463,runner_name:'windows-ci-02'}
  assert.equal(await simulate(()=>local,win,'win'),'local')
  await assert.rejects(simulate(()=>({...local,run_attempt:2}),win,'win'))
  await assert.rejects(simulate(()=>({...local,conclusion:'failure'}),win,'win'))
  const queued = {runner_id:0,steps:[],status:'queued'}
  assert.equal(await simulate(stop=>stop?{...queued,status:'completed',conclusion:'cancelled'}:queued,win,'win'),'hosted')
  await assert.rejects(simulate(stop=>stop?{...queued,status:'completed',conclusion:'cancelled',steps:[{}]}:queued,win,'win'))
})

test('reserve a Mac without disturbing Android observation and enforce the disk floor on arrival', t => {
  if (process.platform === 'win32') return t.skip('bash fixture')
  const home = fs.mkdtempSync(path.join(require('node:os').tmpdir(),'capacity-'))
  t.after(()=>fs.rmSync(home,{recursive:true,force:true}))
  const check = (space, name='mac-ci-arm64-02') => spawnSync('/bin/bash',['-c',`
    uname(){ echo arm64; }
    scutil(){ echo MBP1573; }
    df(){ echo "disk blocks used $SPACE"; }
    source "$1"
  `,'bash',path.join(__dirname,'mac-capacity.sh')],{env:{
    HOME:home,SPACE:String(space),GITHUB_WORKSPACE:home,RUNNER_TEMP:home,
    RUNNER_NAME:name,RUNNER_ENVIRONMENT:'self-hosted',RUNNER_OS:'macOS',RUNNER_ARCH:'ARM64'
  }}).status
  assert.equal(check(12582912),0)
  assert.equal(check(12582912,'mac-ci-arm64-03-Gin'),0)
  assert.notEqual(check(12582911),0)
  assert.notEqual(check(12582912,'other'),0)
  fs.writeFileSync(path.join(home,'.axiom-mac-reserved'),'')
  assert.notEqual(check(12582912),0)
})
