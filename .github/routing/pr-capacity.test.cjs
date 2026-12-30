const test = require('node:test')
const assert = require('node:assert/strict')
const equivalent = require('./pr-equivalent.cjs')
test('metadata only reuses the same successful original gate', async () => {
  const repo = {id:1306396623}, actor = {id:8}
  const current = {id:4,run_attempt:1,head_sha:'sha',display_title:'metadata #1 main base merge 5 linux',
    actor,triggering_actor:actor,path:'.github/workflows/pr-gate.yml',event:'pull_request',
    repository:repo,head_repository:repo,workflow_id:123}
  const previous = {...current,id:3,display_title:'verify #1 main base merge 5 linux',
    status:'completed',conclusion:'success'}
  const pr = {id:42,number:1,draft:false,state:'open',merge_commit_sha:'merge',changed_files:5,
    head:{sha:'sha',repo},base:{ref:'main',sha:'base',repo}}
  current.pull_requests = previous.pull_requests = [pr]
  async function run(change={},event={},step='Validate selected jobs',broken=false) {
    const jobs = Array.from({length:102},(_,id)=>({id,run_id:3,name:'job',conclusion:'skipped'}))
    Object.assign(jobs[101],{name:'pr-gate',runner_id:1,conclusion:'success',steps:[{name:step,conclusion:'success'}]})
    const actions = {getWorkflowRun:async({run_id})=>({data:run_id===4?current:previous}),
      listWorkflowRuns:async()=>({data:{total_count:1,workflow_runs:[{...previous,...change}]}}),
      listJobsForWorkflowRunAttempt:async({page})=>({data:{total_count:102,jobs:jobs.slice((page-1)*100,broken?100:page*100)}})}
    return equivalent({github:{rest:{actions,pulls:{get:async()=>({data:pr})}}},
      context:{runId:4,sha:'merge',payload:{sender:actor,repository:repo,action:'edited',pull_request:pr,...event}}})
  }
  assert.equal(await run({}, {},undefined,true),'')
  assert.equal(await run({pull_requests:[]}), '')
  assert.equal(await run({pull_requests:[{...pr,id:123}]}), '')
  assert.equal(await run({triggering_actor:{id:9}}),'')
  assert.equal(await run({}, {pull_request:{...pr,draft:true}}),'')
  assert.equal(await run({}, {pull_request:{...pr,head:{sha:'sha',repo:{id:1}}}}),'')
  for (const action of ['ready_for_review','converted_to_draft']) assert.equal(await run({}, {action}),'')
  assert.equal(await run(),'3')
  assert.equal(await run({display_title:'verify #1 main base merge 5 hosted'}),'')
  for (const change of [{id:5},{run_attempt:2},{head_sha:'wrong'},{event:'push'},{actor:{id:9}},
    {conclusion:'failure'},{status:'in_progress'},{display_title:'verify #1 main new merge 5 linux'}])
    assert.equal(await run(change),'')
  assert.equal(await run({}, {changes:{base:{}}}),'')
  assert.equal(await run({}, {action:'synchronize'}),'')
  assert.equal(await run({}, {},'Verify equivalent metadata event'),'')
  pr.base.ref='integration/axiom-w10-w24'
  for (const r of [current,previous]) r.display_title=r.display_title.replace('main',pr.base.ref)
  assert.equal(await run(),'3')
})

const fs = require('node:fs')
const yaml = fs.readFileSync(require.resolve('../workflows/pr-capacity.yml'),'utf8')
const AsyncFunction = Object.getPrototypeOf(async function(){}).constructor
const recover = new AsyncFunction('context','github','core','setTimeout',yaml.split('          script: |\n')[1])
const notes = [
  {annotation_level:'failure',message:'The job was not acquired by Runner of type hosted even after multiple attempts'},
  {annotation_level:'notice',message:'Due to capacity constraints, jobs targeting macOS arm64 runners may experience longer queue times.'}
]
async function simulate({attempt=1,change={},job={},pr={},annotations=notes,newer=false,race=false,extra=[],controller=10,manualAtEnd=false}={}) {
  const actor={login:'luckievan'}, repo={id:1306396623}
  const link={id:9,number:2,head:{repo,sha:'a',ref:'topic'},base:{repo,sha:'b',ref:'main'}}
  const source={id:1,workflow_id:464187055,path:'.github/workflows/pr-gate.yml',repository:repo,head_repository:repo,
    actor,triggering_actor:attempt===1?actor:{login:'github-actions[bot]'},event:'pull_request',run_attempt:attempt,status:'completed',conclusion:'failure',
    head_sha:'a',head_branch:'topic',pull_requests:[link],display_title:'verify #2 main b m 4 hosted',...change}
  const context={runId:controller,payload:{workflow_run:source},sha:'b'}
  const candidate={id:3,run_attempt:attempt,run_id:1,head_sha:'a',status:'completed',conclusion:'cancelled',
    runner_id:0,runner_name:'',steps:[],labels:['macos-15'],name:'ios_bundle / Hosted iOS verification'}
  const jobs=[{...candidate,...job},{...candidate,id:4,name:'pr-gate',conclusion:'failure'},...extra.map(x=>({...candidate,...x}))]
  const writes=[]
  let reads=0
  const actions={
    getWorkflowRun:async()=>({data:++reads===2 && race ? {...source,run_attempt:2} :
      manualAtEnd && reads===3 ? {...source,status:'queued'} : source}),
    listWorkflowRuns:async({workflow_id})=>workflow_id==='pr-capacity.yml'
      ? {data:{total_count:2,workflow_runs:[10,11].map(id=>({id,display_title:'Capacity 1 attempt '+attempt}))}}
      : ({data:{total_count:1,workflow_runs:[newer?{...source,id:2}:source]}}),
    listJobsForWorkflowRunAttempt:async()=>({data:{total_count:jobs.length,jobs}})
  }
  const pulls={get:async()=>({data:{...link,user:actor,state:'open',merge_commit_sha:'m',changed_files:4,...pr}})}
  const checks={listAnnotations:async()=>({data:annotations})}
  await recover(context,{rest:{actions,pulls,checks},request:async(url,args)=>writes.push([url,args])},{info(){}},(done,ms)=>{assert.equal(ms,attempt===1?30000:120000);done()})
  return writes
}
test('trusted controller has no PR checkout or input interpolation; one write only',async()=>{
  assert.doesNotMatch(yaml,/checkout|workflow_run:|contents: write|AXIOM_APPLE_POOL/)
  assert.doesNotMatch(yaml.split('script: |')[1],/\$\{\{/)
  assert.match(yaml,/retries: 0/)
  const writes=await simulate()
  assert.equal(writes.length,1)
  assert.equal(writes[0][1].job_id,3)
  const multi=await simulate({extra:[{name:'mac_host',id:7}]})
  assert.equal(multi.length,1)
  assert.match(multi[0][0],/rerun-failed-jobs$/)
})
test('no action on manual, stale, assigned, failed, unknown or raced cases',async()=>{
  for(const options of [{extra:[{id:8}]},{annotations:[...notes,notes[0]]},{annotations:[]},{annotations:notes.slice(1)},{race:true},{newer:true},
    {annotations:[...notes,{message:'Cancelled by user'}]},{pr:{state:'closed'}},{pr:{merge_commit_sha:'other'}},
    {extra:[{name:'sdk',conclusion:'failure'}]},
    ...[{workflow_id:3},{path:'other'},{event:'push'},{run_attempt:2},{head_repository:{id:5}},
      {triggering_actor:{login:'other'}},{conclusion:'cancelled'},{pull_requests:[]}].map(change=>({change})),
    ...[{runner_id:7},{steps:[{}]},{conclusion:'failure'},{labels:['self-hosted']},{run_id:2},
      {head_sha:'x'},{run_attempt:2},{name:'unrecognized'}].map(job=>({job}))])
    assert.deepEqual(await simulate(options),[])
})

test('second bot attempt only, never a third or a manual attempt',async()=>{
  for (const name of ['mac_host','mac_host / darwin','macos / native / Native macos-arm64',
    'ios_bundle / Hosted iOS verification']) {
    const writes=await simulate({attempt:2,job:{name},extra:[{name:'sdk',conclusion:'success'}]})
    assert.deepEqual(writes.map(x=>x[1].job_id),[3])
  }
  assert.deepEqual(await simulate({attempt:3}),[])
  assert.deepEqual(await simulate({attempt:2,change:{triggering_actor:{login:'luckievan'}}}),[])
})

test('duplicate completion sees the old attempt, or a human retries just before POST',async()=>{
  for (const attempt of [1,2]) {
    const writes=await simulate({attempt,controller:10})
    assert.equal(writes.length,1)
    assert.deepEqual(await simulate({attempt,controller:11}),[])
    assert.deepEqual(await simulate({attempt,manualAtEnd:true}),[])
  }
})

test('one unassigned hosted Mac can account for all dependent role failures only', async()=>{
  const names = ['headless / Hosted Mac verification','mac_bundle / Hosted Mac verification']
  const extra = ['macos / required','mac_host / required','apple (ios-arm64) / required',
    'apple (ios-simulator-arm64) / required','apple_adapter / required']
    .map((name,i)=>({name,id:10+i,conclusion:'failure'}))
  for (const name of names) {
    assert.deepEqual((await simulate({job:{name},extra})).map(x=>x[1].job_id),[3])
    for (const changed of [{runner_id:7},{steps:[{}]},{conclusion:'failure'}])
      assert.deepEqual(await simulate({job:{name,...changed},extra}),[])
    assert.deepEqual(await simulate({job:{name},extra:[...extra,{id:8,name:'mcp',conclusion:'failure'}]}),[])
  }
  assert.deepEqual(await simulate({job:{name:names[0]},extra:[{id:8,name:names[1]}]}),[])
})

test('reject stale merges on admission, after planning and at final proof', async () => {
  const pr = {id:42, number:274, draft:false, state:'open', merge_commit_sha:'d263',
    head:{sha:'68a3',repo:{id:1}}, base:{ref:'main',sha:'c0b5',repo:{id:1}}}
  let live = pr
  let base = 'c0b5'
  const github = {rest:{pulls:{get:async()=>({data:live})},
    git:{getRef:async({ref})=>{
      assert.equal(ref,'heads/main')
      return {data:{object:{sha:base}}}
    }}}}
  const context = {sha:'d263',payload:{pull_request:pr}}
  const check = () => equivalent.requireCurrent({github,context})
  for (const change of [{head:{...pr.head,sha:'4caf'}}, {base:{...pr.base,sha:'new'}},
    {base:{...pr.base,ref:'release'}}, {merge_commit_sha:'e550'}, {merge_commit_sha:null},
    {state:'closed'}, {draft:true}, {head:{...pr.head,repo:null}}]) {
    live = pr
    await check()
    live = {...pr,...change}
    await assert.rejects(check, /no longer matches/)
  }
  live = pr
  base = '175f'
  await assert.rejects(check, /no longer matches/)
  const read = name => require('node:fs').readFileSync(require.resolve('../workflows/'+name+'.yml'),'utf8')
  const gate = read('pr-gate')
  assert.match(gate,/&current-merge[\s\S]*requireCurrent[\s\S]*- id: select[\s\S]*- \*current-merge\n  docs:/)
  assert.match(gate,/Validate selected jobs[\s\S]*Metadata proof changed[\s\S]*- \*current-merge/)
  assert.match(gate,/pr-checks-.*'metadata'.*'verify'/)
})

test('late metadata cannot cancel another run or attempt in PR producer groups', () => {
  // #274: verify planned at 12:25:46, older metadata arrived at 12:26:18.
  for (const name of ['g0-platform-adapters','semantic-sdk-producer-contract','skia-sdk-r1-full-producer']) {
    const yaml = require('node:fs').readFileSync(require.resolve('../workflows/'+name+'.yml'),'utf8')
    const [,group] = yaml.match(/concurrency:\n  group: (.+)\n  cancel-in-progress: true/)
    const key = (run,attempt=1) => group.replaceAll('github.run_id',String(run))
      .replaceAll('github.run_attempt',String(attempt))
    assert.notEqual(key(52108112991), key(52108094629))
    assert.notEqual(key(52108112991), key(52108112991,2))
    assert.equal(key(52108112991),key(52108112991,1))
    if (name === 'g0-platform-adapters') assert.match(group,/inputs.platform/)
  }
})
