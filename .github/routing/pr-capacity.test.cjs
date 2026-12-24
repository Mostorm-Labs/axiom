const test = require('node:test')
const assert = require('node:assert/strict')
const equivalent = require('./pr-equivalent.cjs')
test('metadata only reuses the same successful original gate', async () => {
  const current = {id:4,run_attempt:1,head_sha:'sha',display_title:'metadata #1 main base merge 5 hosted',actor:{id:8},path:'pr'}
  const previous = {...current,id:3,event:'pull_request',display_title:'verify #1 main base merge 5 hosted',
    head_repository:{id:1306396623},status:'completed',conclusion:'success'}
  const pr = {head:{sha:'sha',repo:{id:1306396623}},base:{ref:'main'}}
  async function run(change={},event={},step='Validate selected jobs') {
    const actions = {getWorkflowRun:async()=>({data:current}),
      listWorkflowRuns:async()=>({data:{total_count:1,workflow_runs:[{...previous,...change}]}}),
      listJobsForWorkflowRunAttempt:async()=>({data:{total_count:1,jobs:[{name:'pr-gate',runner_id:1,
        conclusion:'success',steps:[{name:step,conclusion:'success'}]}]}})}
    return equivalent({github:{rest:{actions}},context:{payload:{action:'edited',pull_request:pr,...event}}})
  }
  assert.equal(await run(),'3')
  for (const change of [{id:5},{run_attempt:2},{head_sha:'wrong'},{event:'push'},{actor:{id:9}},
    {conclusion:'failure'},{status:'in_progress'},{display_title:'verify #1 main new merge 5 hosted'}])
    assert.equal(await run(change),'')
  assert.equal(await run({}, {changes:{base:{}}}),'')
  assert.equal(await run({}, {action:'synchronize'}),'')
  assert.equal(await run({}, {},'Verify equivalent metadata event'),'')
})
