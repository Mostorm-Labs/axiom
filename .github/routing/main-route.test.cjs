const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const {spawnSync} = require('node:child_process')
const route = require('./main-route.cjs')
require('./main-mac-python.test.cjs')
const createdAt = '2026-01-01T00:00:00Z'
const run = {id:12, created_at:createdAt, head_sha:'a', head_branch:'main', event:'push',
  path:'.github/workflows/main-local-mac.yml', head_repository:{id:1306396623,full_name:'Mostorm-Labs/axiom'},
  actor:{login:'luckievan'}, triggering_actor:{login:'luckievan'}, run_attempt:1}
const job = {status:'completed', runner_name:'mac-ci-arm64-02', runner_id:490, conclusion:'success',
  runner_group_name:'default', runner_group_id:1, labels:['self-hosted','macOS','ARM64'],
  run_id:12, run_attempt:1, name:'verify', head_sha:'a', head_branch:'main'}
const gin = {...job, runner_name:'mac-ci-arm64-03-Gin', runner_id:666}
async function simulate(state, runs=[run]) {
  let time = 0, cancelled = false
  const actions = {
    listWorkflowRuns:async () => ({data:{workflow_runs:runs}}),
    listJobsForWorkflowRun:async () => ({data:{jobs:[state(cancelled)]}}),
    cancelWorkflowRun:async request => {
      assert.equal(request.run_id,12)
      assert.equal(time,300000)
      cancelled = true
    }
  }
  return route({github:{rest:{actions}},context:{repo:{}, sha:'a'}, createdAt,
    platform:'mac', core:{info(){}}, now:()=>time, sleep:async ms=>{time+=ms}})
}
test('accept only successful expected runner', async () => {
  for (const host of [job,gin]) assert.equal(await simulate(()=>host),'local')
  for (const change of [{runner_id:463},{conclusion:'failure'},{conclusion:'skipped'}])
    await assert.rejects(simulate(()=>({...job,...change})))
})
test('ignore foreign revisions, fail on ambiguity', async () => {
  await assert.rejects(simulate(()=>job,[{...run,head_sha:'b'}]),/Missing main Mac run/)
  await assert.rejects(simulate(()=>job,[run,run]))
  await assert.rejects(simulate(()=>gin,[{...run,triggering_actor:{login:'other'}}]),/Unexpected main Mac source/)
  await assert.rejects(simulate(()=>gin,[{...run,head_repository:{...run.head_repository,id:2}}]),/Unexpected main Mac source/)
})
test('only a confirmed unassigned cancellation permits fallback', async () => {
  assert.equal(await simulate(()=>({status:'completed',conclusion:'skipped',runner_id:0})),'hosted')
  const queued={status:'queued',runner_id:0}
  const cancelled={status:'completed',conclusion:'cancelled',runner_id:0}
  assert.equal(await simulate(stop=>stop?cancelled:queued),'hosted')
  await assert.rejects(simulate(stop=>stop?{...cancelled,runner_id:490,runner_name:job.runner_name}:queued))
  assert.equal(await simulate(stop=>stop?gin:queued),'local')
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
      GITHUB_REPOSITORY_ID:'1306396623',GITHUB_EVENT_NAME:'push',GITHUB_REF:'refs/heads/main',
      GITHUB_ACTOR:'luckievan',GITHUB_TRIGGERING_ACTOR:'luckievan',GITHUB_JOB:'verify',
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
    assert.match(fs.readFileSync(path.join(__dirname,name),'utf8'),/bash \.github\/routing\/mac-identity\.sh/)
  assert.match(workflow,/if: always\(\) && steps\.identity\.outcome == 'success' && runner\.environment == 'self-hosted'/)
})
