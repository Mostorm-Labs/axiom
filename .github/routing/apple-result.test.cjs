const test = require('node:test')
const assert = require('node:assert/strict')
const observe = require('./apple-result.cjs')
const run = {display_title:'Apple request 11', id:12, event:'workflow_run', head_branch:'main',
  path:'.github/workflows/pr-apple-controller.yml', head_sha:'base', run_attempt:1,
  head_repository:{full_name:'Mostorm-Labs/axiom'}}
const job = {run_id:12, run_attempt:1, name:'Route adapter merge', head_sha:'base', status:'completed',
  conclusion:'success', steps:[{name:'Verified on isolated PR VM',conclusion:'success'}]}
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
