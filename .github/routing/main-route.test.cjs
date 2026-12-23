const test = require('node:test')
const assert = require('node:assert/strict')
const route = require('./main-route.cjs')
const createdAt = '2026-01-01T00:00:00Z'
const run = {id:12, created_at:createdAt, head_sha:'a', head_branch:'main', event:'push',
  path:'.github/workflows/main-local-mac.yml', head_repository:{full_name:'Mostorm-Labs/axiom'},
  actor:{login:'luckievan'}, run_attempt:1}
const job = {status:'completed', runner_name:'mac-ci-arm64-02', runner_id:490, conclusion:'success'}
async function simulate(state, runs=[run]) {
  let time = 0, cancelled = false
  const actions = {
    listWorkflowRuns:async () => ({data:{workflow_runs:runs}}),
    listJobsForWorkflowRun:async () => ({data:{jobs:[state(cancelled)]}}),
    cancelWorkflowRun:async request => {
      assert.equal(request.run_id,12)
      assert.equal(time,180000)
      cancelled = true
    }
  }
  return route({github:{rest:{actions}},context:{repo:{}, sha:'a'}, createdAt,
    platform:'mac', core:{info(){}}, now:()=>time, sleep:async ms=>{time+=ms}})
}
test('accept only successful expected runner', async () => {
  assert.equal(await simulate(()=>job),'local')
  for (const change of [{runner_id:463},{conclusion:'failure'},{conclusion:'skipped'}])
    await assert.rejects(simulate(()=>({...job,...change})))
})
test('ignore foreign revisions, fail on ambiguity', async () => {
  assert.equal(await simulate(()=>job,[{...run,head_sha:'b'}]),'hosted')
  await assert.rejects(simulate(()=>job,[run,run]))
})
test('only a confirmed unassigned cancellation permits fallback', async () => {
  const queued={status:'queued',runner_id:0}
  const cancelled={status:'completed',conclusion:'cancelled',runner_id:0}
  assert.equal(await simulate(stop=>stop?cancelled:queued),'hosted')
  await assert.rejects(simulate(stop=>stop?{...cancelled,runner_id:490,runner_name:job.runner_name}:queued))
  await assert.rejects(simulate(()=>queued))
  await assert.rejects(simulate(()=>cancelled))
})
