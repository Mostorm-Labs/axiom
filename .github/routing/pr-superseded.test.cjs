const test = require('node:test')
const assert = require('node:assert/strict')
const read = name => require('node:fs').readFileSync(require.resolve('../workflows/'+name+'.yml'), 'utf8')
const controller = read('pr-superseded')
const AsyncFunction = Object.getPrototypeOf(async function(){}).constructor
const select = new AsyncFunction('github','context',controller.split('          script: |\n')[1].split('\n  retire:')[0])
const repository = {id:1306396623}
const latest = 'f'.repeat(40)
const live = {number:12,head:{sha:latest,repo:repository,ref:'topic'},base:{repo:repository},state:'open',draft:false}

// Render the actual entry group and title with the PR event, independently
// of the REST data that the default-branch controller sees.
function request(entry,id,sha,action='synchronize',number=12,attempt=1) {
  const yaml = read(entry)
  const pr = {...live,number,head:{...live.head,sha},draft:action==='converted_to_draft',changed_files:2,
    base:{...live.base,sha:'b'.repeat(40)}}
  const github = {run_id:id,run_attempt:attempt,base_ref:'main',sha:'c'.repeat(40),
    event:{number,pull_request:pr,action,changes:{}}}
  const render = text => text.replace(/\$\{\{ (.*?) \}\}/g,(_,expr)=>new Function('github','return '+expr)(github))
  const title = render(yaml.match(/run-name: >-\n((?:  .*\n)+)/)[1].trim().replace(/\n  /g,' '))
  const [,group,cancel] = yaml.match(/concurrency:\n(?:  #.*\n)*  group: (.*)\n  cancel-in-progress: (.*)/)
  return {group:render(group),cancel:JSON.parse(cancel),run:{id,run_number:id,run_attempt:attempt,
    repository,head_repository:repository,head_branch:'topic',head_sha:sha,pull_requests:[],
    path:'.github/workflows/'+entry+'.yml',workflow_id:entry==='pr-gate'?1:2,event:'pull_request',
    display_title:title,status:'queued',conclusion:null}}
}

async function targets(run,rows,pr=live) {
  const actions = {getWorkflowRun:async()=>({data:run}),listWorkflowRuns:Symbol()}
  const github = {rest:{actions,pulls:{get:async()=>({data:pr})}},paginate:async(api,args)=>{
    assert.equal(api,actions.listWorkflowRuns)
    assert.equal(args.workflow_id,run.workflow_id)
    assert.equal(args.event,'pull_request')
    return rows
  }}
  return select(github,{payload:{workflow_run:run,repository}})
}

// GitHub replaces an existing pending member even with cancel-in-progress
// false. Admission order can differ from event and runner start order.
function enqueue(slots,{group,cancel,run}) {
  const key = group.toLowerCase()
  const slot = slots.get(key) || {}
  if (slot.pending) slot.pending.conclusion = 'cancelled'
  if (slot.running && cancel) slot.running.conclusion = 'cancelled'
  if (run.status === 'in_progress') slot.running = run
  else slot.pending = run
  slots.set(key,slot)
}

test('same-group negative control: disabling in-progress cancellation still loses the pending head',()=>{
  const slots = new Map()
  const pending = {status:'queued'}
  enqueue(slots,{group:'PR',cancel:false,run:pending})
  enqueue(slots,{group:'pr',cancel:false,run:{status:'queued'}})
  assert.equal(pending.conclusion,'cancelled')
})

for (const entry of ['pr-gate','windows-workroot-tests']) {
  test(entry+' retires only older queued or running attempts for the same PR and a different head', async()=>{
    const old = 'a'.repeat(40)
    const queued = request(entry,1,old)
    const running = request(entry,2,old,'opened',12,2)
    running.run.status = 'in_progress'
    const current = request(entry,9,latest)
    const duplicate = request(entry,8,latest)
    const foreign = request(entry==='pr-gate'?'windows-workroot-tests':'pr-gate',3,old)
    const draft = request(entry,4,old,'converted_to_draft')
    const other = request(entry,5,old,'opened',123)
    const future = request(entry,10,'d'.repeat(40))
    const metadata = request('pr-gate',6,latest,'edited')
    const keep = [current,duplicate,foreign,draft,other,future,metadata]
    const slots = new Map()
    const events = [current,running,...keep.slice(1),queued]
    for (const item of events) enqueue(slots,item)
    const rows = events.map(e=>e.run)
    const groups = await targets(current.run,rows)
    assert.deepEqual(groups.sort(),[queued.group,running.group].sort())
    const [,key,flag] = controller.match(/concurrency:\n      group: (.*)\n      cancel-in-progress: (.*)/)
    assert.equal(key,'${{ matrix.group }}')
    for (const group of groups) enqueue(slots,{group,cancel:JSON.parse(flag),run:{status:'queued'}})
    for (const item of [queued,running]) assert.equal(item.run.conclusion,'cancelled')
    for (const item of keep) assert.equal(item.run.conclusion,null)
    // A delayed retirement cannot hit a force-push back to the old SHA or a new attempt.
    assert.ok(!groups.includes(request(entry,11,old).group))
    assert.ok(!groups.includes(request(entry,2,old,'opened',12,3).group))
    for (const event of [queued,draft,metadata,future]) assert.deepEqual(await targets(event.run,rows),[])
    for (const change of [{state:'closed'},{draft:true},{head:{...live.head,sha:old}}])
      assert.deepEqual(await targets(current.run,rows,{...live,...change}),[])
    for (const change of [{event:'push'},{path:'.github/workflows/sdk-execute.yml'},{workflow_id:99},
      {pull_requests:[{number:123}]},{head_repository:{id:9}},{status:'completed'},{conclusion:'cancelled'}])
      assert.deepEqual(await targets(current.run,[{...queued.run,...change}]),[])
  })
}
test('the observer only reads the two entries and never executes PR input',()=>{
  assert.match(controller,/workflows: \[PR checks, Hosted Windows workspace tests\]\n    types: \[requested\]/)
  assert.doesNotMatch(controller,/checkout@|: write|secrets\.|self-hosted|actions\/download-artifact/)
})
