const test = require('node:test')
const assert = require('node:assert/strict')
const observe = require('./apple-result.cjs')
const run = {display_title:'Apple request 11', id:12, event:'workflow_run', head_branch:'main',
  path:'.github/workflows/pr-apple-controller.yml', head_sha:'base', run_attempt:1,
  head_repository:{full_name:'Mostorm-Labs/axiom'}}
const job = {run_id:12, run_attempt:1, name:'Route adapter merge', head_sha:'base', status:'completed',
  conclusion:'success', steps:[{name:'Verified on isolated PR Mac',conclusion:'success'}]}
function check(jobs, runs=[run]) {
  const actions = {
    listWorkflowRuns:async()=>({data:{workflow_runs:runs}}),
    listJobsForWorkflowRunAttempt:async()=>({data:{jobs}}),
    getWorkflowRun:async()=>({data:{status:'completed'}})
  }
  return observe({github:{rest:{actions}},context:{runId:11,sha:'merge'},base:'base',
    role:'adapter',sleep:async()=>{},core:{info(){}}})
}
test('exact local success or explicit cancellation only',async()=>{
  assert.equal(await check([job]),'local')
  const step = {name:'Confirmed unassigned cancellation',conclusion:'success'}
  assert.equal(await check([{...job,steps:[step]}]),'hosted')
  await assert.rejects(check([{...job,steps:job.steps.concat(step)}]))
})
test('reject stale, wrong, missing, failed or skipped results',async()=>{
  for (const change of [{name:'Route adapter old'}, {run_id:9}, {run_attempt:2}, {steps:[]},
    {conclusion:'skipped'}, {conclusion:'cancelled'}, {conclusion:'failure'}])
    await assert.rejects(check([{...job,...change}]))
  for (const runs of [[], [run,run], [{...run,head_branch:'fork'}], [{...run,event:'pull_request'}]])
    await assert.rejects(check([job],runs))
})

const fs = require('node:fs')
test('only a reviewed same-repository pair splits the bundle',()=>{
  const gate=fs.readFileSync(require.resolve('../workflows/pr-gate.yml'),'utf8')
  const expression=gate.split('      reviewed: >-')[1].split('      prior:')[0].trim().slice(3,-2)
  const reviewed=new Function('github','vars','format','startsWith','return !!('+expression+')')
  const repository='Mostorm-Labs/axiom'
  const pr={head:{repo:{full_name:repository},sha:'h'},base:{sha:'b'},user:{login:'luckievan'}}
  const github={repository,sha:'abc',event:{action:'opened',pull_request:pr},actor:'luckievan',
    triggering_actor:'luckievan',base_ref:'main'}
  const vars={AXIOM_PR_02_ID:'902',AXIOM_APPLE_POOL:'isolated-dual-v1',AXIOM_APPLE_REVIEW:'b:h'}
  const check=(g={},v={})=>reviewed({...github,...g},{...vars,...v},(_,b,h)=>b+':'+h,(s,p)=>s.startsWith(p))
  assert.equal(check(),true)
  assert.equal(check({},{AXIOM_MAC_POLICY:'hosted'}),false)
  assert.equal(check({sha:'1abc'},{AXIOM_MAC_POLICY:'auto'}),false)
  assert.equal(check({},{AXIOM_MAC_POLICY:'auto'}),true)
  assert.equal(check({},{AXIOM_PR_MAC_POLICY:'03'}),false)
  assert.equal(check({},{AXIOM_PR_02_ID:''}),false)
  assert.equal(check({},{AXIOM_APPLE_POOL:''}),false)
  assert.equal(check({},{AXIOM_APPLE_REVIEW:'old:h'}),false)
  assert.equal(check({triggering_actor:'other'}),false)
  assert.equal(check({event:{action:'opened',pull_request:{...pr,head:{repo:{full_name:'fork'},sha:'h'}}}}),false)
  assert.equal(check({event:{action:'edited',changes:{},pull_request:pr}}),false)
  assert.equal((gate.match(/needs.classify.outputs.reviewed != 'true'/g)||[]).length,4)
})
