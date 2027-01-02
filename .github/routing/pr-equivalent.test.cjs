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
  async function run(change={},event={},step='Validate selected jobs',broken=false,identity) {
    const jobs = Array.from({length:102},(_,id)=>({id,run_id:3,name:'job',conclusion:'skipped'}))
    if (identity) Object.assign(jobs[0],{name:'identity',runner_id:2,conclusion:identity,
      steps:[{name:'Validate synchronized SDK version',conclusion:identity}]})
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
  assert.equal(await run({}, {}, undefined, false, 'success'),'3')
  assert.equal(await run({}, {}, undefined, false, 'failure'),'')
  assert.equal(await run({display_title:'verify #1 main base merge 5 hosted'}),'')
  for (const change of [{id:5},{run_attempt:2},{head_sha:'wrong'},{event:'push'},{actor:{id:9}},
    {conclusion:'failure'},{conclusion:'cancelled'},{status:'in_progress'},{display_title:'verify #1 main new merge 5 linux'}])
    assert.equal(await run(change),'')
  assert.equal(await run({}, {changes:{base:{}}}),'')
  assert.equal(await run({}, {action:'synchronize'}),'')
  assert.equal(await run({}, {},'Verify equivalent metadata event'),'')
  pr.base.ref='integration/axiom-w10-w24'
  for (const r of [current,previous]) r.display_title=r.display_title.replace('main',pr.base.ref)
  assert.equal(await run(),'3')
})

test('static SDK version and reused metadata plans never start a build', () => {
  const workflow = require('node:fs').readFileSync(require.resolve('../workflows/pr-gate.yml'),'utf8')
  const jobs = Object.fromEntries([...workflow.split('\njobs:\n')[1].matchAll(/^  ([\w-]+):\n((?:^    .*\n|^\n)*)/gm)]
    .map(([,name,body])=>[name,body]))
  const enabled = (expr, selected) => {
    const needs = {classify:{result:'success',outputs:{selected:JSON.stringify(selected),targets:'[]',groups:'[]'}}}
    return new Function('needs','contains','fromJSON','cancelled',
      'return ('+expr.trim().replace(/^>-\s*/, '').replace(/^"|"$/g, '')+')')(
      needs,(xs,x)=>xs.includes(x),JSON.parse,()=>false)
  }
  const dispatch = selected => Object.entries(jobs)
    .filter(([name,body])=> !['classify','pr-gate'].includes(name) &&
      enabled(body.match(/^    if: (.+(?:\n      .+)*)/m)[1],selected)).map(([name])=>name)
  assert.deepEqual(dispatch(['identity']),['identity'])
  assert.deepEqual(dispatch([]),[])
  assert.deepEqual(dispatch(['web']),['sdk'])
  const steps = jobs.identity.split(/^      - /m).slice(1)
  const active = steps.filter(step=>{
    const condition = step.match(/^(?:        )?if: (.+(?:\n          .+)*)/m)
    return !condition || enabled(condition[1],['identity'])
  })
  assert.equal(active.length,2)
  assert.match(active[0],/^uses: actions\/checkout@/)
  assert.match(active[1],/^name: Validate synchronized SDK version\n        run: python3 -m tools\.ci\.version_scope\s*$/)
  assert.match(workflow,/if \[\[ "\$PRIOR" =~ [^\n]+\n\s+echo 'selected=\[\]'/)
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
  assert.match(gate,/run-name:[\s\S]*'metadata'.*'verify'/)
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
