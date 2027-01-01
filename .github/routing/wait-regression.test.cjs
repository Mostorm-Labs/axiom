const test = require('node:test')
const assert = require('node:assert/strict')
const wait = require('./wait-regression.cjs')
const sha = 'a'.repeat(40), ref = 'refs/tags/v3.1.0'
const context = {repo:{owner:'Mostorm-Labs',repo:'axiom'}, ref, sha, runId:42, actor:'luckievan', eventName:'push'}
const run = {id:42,path:'.github/workflows/sdk-preview-release.yml',event:'push',run_attempt:1,run_number:250,
  head_sha:sha,head_branch:'v3.1.0',repository:{id:1306396623},head_repository:{id:1306396623},
  actor:{login:'luckievan'},triggering_actor:{login:'luckievan'},status:'in_progress'}
const job = {id:7,name:'sdk / regression-proof',run_id:42,run_attempt:1,head_sha:sha,status:'completed',
  conclusion:'success',runner_id:1,steps:[{name:'Bind regression to this SDK candidate',status:'completed',conclusion:'success'}]}
function fixture({runChange={}, jobs=[job], commit=sha}={}) {
  let waits=0
  const github={rest:{actions:{getWorkflowRun:async()=>({data:{...run,...runChange}}),
    listJobsForWorkflowRunAttempt:async()=>({data:{total_count:jobs.length,jobs}})},
    repos:{getCommit:async()=>({data:{sha:commit}})}}}
  return {github,context,build:250,rounds:2,sleep:async ms=>{assert.equal(ms,30000);++waits},waits:()=>waits}
}
test('accepts exact successful same-run proof',async()=>{
  const args=fixture()
  assert.equal(await wait(args),['common',42,1,sha,ref].join(':'))
})
function fetchError(status=500, method='GET') {
  return Object.assign(new Error('fetch failed'), {name:'HttpError',status,request:{method}})
}
test('a transient jobs GET discards the partial list and starts at the live run',async()=>{
  const tag='v2.13.0-rc.1'
  const args=fixture({runChange:{head_branch:tag}})
  args.auto=true
  args.context={...context,ref:'refs/tags/'+tag}
  const actions=args.github.rest.actions, original=actions.getWorkflowRun
  const reads=[]
  args.sleep=async ms=>reads.push(ms)
  actions.getWorkflowRun=async query=>{reads.push('run');return original(query)}
  let interrupted=false
  actions.listJobsForWorkflowRunAttempt=async({page})=>{
    reads.push(page)
    if (page===2) {interrupted=true;throw fetchError()}
    if (interrupted) return {data:{total_count:1,jobs:[job]}}
    const jobs=Array.from({length:100},(_,id)=>({id,name:'other'}))
    return {data:{total_count:101,jobs}}
  }
  assert.equal(await wait(args),['common',42,1,sha,args.context.ref].join(':'))
  assert.deepEqual(reads,['run',1,2,2000,'run',1,'run'])
})
test('transient reads share a bounded budget across endpoints and polls',async()=>{
  const args=fixture()
  const delays=[]
  args.sleep=async ms=>delays.push(ms)
  let reads=0
  args.github.rest.actions.listJobsForWorkflowRunAttempt=async()=>{
    if (++reads===1) throw fetchError(503)
    return {data:{total_count:1,jobs:[reads===2 ? {...job,status:'queued'} : job]}}
  }
  args.github.rest.repos.getCommit=async()=>{throw fetchError(502)}
  await assert.rejects(wait(args),/fetch failed/)
  assert.equal(reads,4)
  assert.deepEqual(delays,[2000,30000,5000])
})
test('lost final GET cannot reuse a prior proof after cancellation or failed regression',async()=>{
  for (const cancelled of [true,false]) {
    const args=fixture()
    args.sleep=async ms=>assert.equal(ms,2000)
    let reads=0
    args.github.rest.actions.getWorkflowRun=async()=>{
      if (++reads===2) throw fetchError()
      return {data:reads>2 && cancelled ? {...run,status:'completed'} : run}
    }
    args.github.rest.actions.listJobsForWorkflowRunAttempt=async()=>({
      data:{total_count:1,jobs:[reads>2 ? {...job,conclusion:'failure'} : job]}})
    await assert.rejects(wait(args),cancelled ? /no longer matches/ : /Regression failed/)
    assert.equal(reads,3)
  }
})
test('permanent, unclassified and non-GET errors never retry',async()=>{
  for (const error of [fetchError(401),fetchError(403),fetchError(404),fetchError(422),
    fetchError(500,'POST'),new Error('fetch failed')]) {
    const args=fixture()
    args.github.rest.actions.getWorkflowRun=async()=>{throw error}
    await assert.rejects(wait(args),err=>err===error)
    assert.equal(args.waits(),0)
  }
})
test('later automatic attempt requires regression from the same attempt',async()=>{
  const args=fixture({runChange:{run_attempt:2}, jobs:[{...job,run_attempt:2}]})
  args.attempt=2
  args.auto=true
  assert.equal(await wait(args),['common',42,2,sha,ref].join(':'))
  args.github.rest.actions.listJobsForWorkflowRunAttempt=async()=>({data:{total_count:1,jobs:[job]}})
  await assert.rejects(wait(args),/Unrelated regression proof/)
})
test('different admitted retrying maintainer stays bound to the live run',async()=>{
  const args=fixture({runChange:{run_attempt:2,triggering_actor:{login:'bob'}},jobs:[{...job,run_attempt:2}]})
  args.attempt=2; args.auto=true; args.triggeringActor='bob'
  assert.equal(await wait(args),['common',42,2,sha,ref].join(':'))
  args.triggeringActor='carol'
  await assert.rejects(wait(args),/Release run no longer matches/)
})
test('admitted tag dispatch waits on its own regression',async()=>{
  const args=fixture({runChange:{event:'workflow_dispatch'}})
  args.context={...context,eventName:'workflow_dispatch'}
  args.auto=true
  assert.equal(await wait(args),['common',42,1,sha,ref].join(':'))
  args.auto=false
  await assert.rejects(wait(args))
})
test('failure, cancellation, stale results and drift never authorize',async()=>{
  for (const change of [{conclusion:'failure'},{conclusion:'cancelled'},{run_attempt:2},{head_sha:'b'.repeat(40)},
    {runner_id:0},{steps:[]},{steps:[{...job.steps[0],conclusion:'skipped'}]}])
    await assert.rejects(wait(fixture({jobs:[{...job,...change}]})))
  await assert.rejects(wait(fixture({commit:'b'.repeat(40)})))
  await assert.rejects(wait(fixture({runChange:{run_number:251}})))
  await assert.rejects(wait(fixture({jobs:[job,{...job,id:8}]})))
  const pending=fixture({jobs:[]})
  await assert.rejects(wait(pending),/deadline/)
  assert.equal(pending.waits(),1)
})
test('cancellation or a new attempt before return blocks signing',async()=>{
  for (const change of [{status:'completed'}, {run_attempt:2}]) {
    const args=fixture()
    let calls=0
    args.github.rest.actions.getWorkflowRun=async()=>({data:++calls === 1 ? run : {...run,...change}})
    await assert.rejects(wait(args))
  }
})
test('automatic wait accepts only an unchanged tag on current main ancestry',async()=>{
  const args=fixture()
  args.auto=true
  args.context={...context,actor:'alice'}
  args.github.rest.actions.getWorkflowRun=async()=>({data:{...run,actor:{login:'alice'},triggering_actor:{login:'alice'}}})
  const advanced='b'.repeat(40)
  args.github.rest.repos.getCommit=async({ref:which})=>({data:{sha:which === ref ? sha : advanced}})
  args.github.rest.repos.compareCommitsWithBasehead=async()=>({data:{status:'ahead',base_commit:{sha},merge_base_commit:{sha}}})
  assert.equal(await wait(args),['common',42,1,sha,ref].join(':'))
  args.github.rest.repos.compareCommitsWithBasehead=async()=>({data:{status:'diverged',base_commit:{sha},merge_base_commit:{sha}}})
  await assert.rejects(wait(args))
  args.github.rest.repos.getCommit=async()=>({data:{sha:advanced}})
  await assert.rejects(wait(args))
})
test('an incomplete changing jobs list is retried without granting approval',async()=>{
  const args=fixture()
  let calls=0
  args.github.rest.actions.listJobsForWorkflowRunAttempt=async()=>({data:++calls === 1
    ? {total_count:2,jobs:[job]} : {total_count:1,jobs:[job]}})
  assert.equal(await wait(args),['common',42,1,sha,ref].join(':'))
  assert.equal(args.waits(),1)
})
test('the Windows signing step requires the regression guard first',()=>{
  const yaml=require('node:fs').readFileSync(require.resolve('../workflows/sdk-execute.yml'),'utf8')
  const job=yaml.split('\n  build-windows:\n')[1].split('\n  windows-relay:\n')[0]
  const unsigned=job.indexOf('name: Verify unsigned desktop')
  const guard=job.indexOf('name: Recheck same-run regression before product signing')
  const signing=job.indexOf('name: Sign only the accepted desktop batch')
  assert.ok(unsigned >= 0 && unsigned < guard && guard < signing)
  assert.match(job.slice(guard,signing),/wait-regression\.cjs/)
  assert.match(job.slice(guard,signing),/if: github.event_name == 'push' \|\| env.AXIOM_AUTO_WINDOWS == 'true'/)
  assert.match(job.slice(guard,signing),/\*admit/)
  assert.match(job,/AXIOM_AUTO_WINDOWS: .*startsWith/)
  assert.ok(job.indexOf('Verify CI-01 source and admission (shadow)') < job.indexOf('Stage private Windows inputs'))
  assert.ok(job.indexOf('Verify CI-01 source and admission (shadow)') < job.indexOf('Verify unsigned desktop'))
  assert.match(job,/python -m tools\.release\.trusted_run windows/)
  assert.match(job,/name: Remove CI-01 working files[\s\S]*?if: always\(\)/)
})
test('the native producer compiles before waiting and stages after proof',()=>{
  const yaml=require('node:fs').readFileSync(require.resolve('../workflows/rn-execute.yml'),'utf8')
  const job=yaml.split('\n  native:\n')[1].split('\n  # An assignment probe')[0]
  const compile=job.indexOf('name: Compile unsigned native SDKs')
  const guard=job.indexOf('name: Require same-run regression before native staging')
  const stage=job.indexOf('name: Build native SDKs and verify native payloads')
  assert.ok(compile >= 0 && compile < guard && guard < stage)
  assert.match(job.slice(guard,stage),/wait-regression\.cjs/)
  assert.match(job.slice(guard,stage),/Recheck Apple source after regression[\s\S]*trusted_run apple/)
  assert.ok(job.indexOf('Verify Apple source and admission (shadow)') < compile)
  assert.ok(job.indexOf('Bind automatic Apple producer identity') < compile)
  assert.match(job,/AXIOM_AUTO_APPLE: .*startsWith/)
  assert.match(job.slice(stage),/AXIOM_REGRESSION_PROOF: \$\{\{ steps.native_regression.outputs.result \}\}/)
  assert.match(job,/name: Check removal on this hosted producer even on cancellation[\s\S]*?if: always\(\)/)
})

test('candidate signing waits for its own first push, never a later candidate or attempt',async()=>{
  const branch='v3.1.0-rc.2'
  const args=fixture({runChange:{head_branch:branch}})
  args.auto=true
  args.context={...context,ref:'refs/tags/'+branch}
  assert.equal(await wait(args),['common',42,1,sha,args.context.ref].join(':'))
  for (const change of [{attempt:2},{auto:false},{context:{...args.context,eventName:'workflow_dispatch'}},
    {context:{...args.context,ref:ref+'-rc.3'}},{context:{...args.context,ref:ref+'-rc.02'}}])
    await assert.rejects(wait({...args,...change}))
})
