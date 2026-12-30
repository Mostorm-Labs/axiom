const test = require('node:test')
const assert = require('node:assert/strict')
const observe = require('./apple-result.cjs')
const run = {display_title:'Apple request 11', id:12, event:'workflow_run', head_branch:'main',
  path:'.github/workflows/pr-apple-controller.yml', head_sha:'base', run_attempt:1,
  head_repository:{full_name:'Mostorm-Labs/axiom'}}
const job = {run_id:12, run_attempt:1, name:'Route adapter merge', head_sha:'base', status:'completed',
  conclusion:'success', steps:[{name:'Verified on reviewed PR Mac',conclusion:'success'}]}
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
  const reviewed=new Function('github','vars','steps','format','startsWith','contains','fromJSON','return !!('+expression+')')
  const repository='Mostorm-Labs/axiom'
  const pr={head:{repo:{full_name:repository},sha:'h'},base:{sha:'b'},user:{login:'luckievan'}}
  const github={repository,sha:'abc',event:{action:'opened',pull_request:pr},actor:'luckievan',
    triggering_actor:'luckievan',base_ref:'main'}
  const vars={AXIOM_APPLE_POOL:'reviewed-existing-v1',AXIOM_APPLE_REVIEW:'b:h'}
  const check=(g={},v={},mac='single',groups=[])=>reviewed({...github,...g},{...vars,...v},
    {select:{outputs:{mac,groups:JSON.stringify(groups)}}},(_,b,h)=>b+':'+h,(s,p)=>s.startsWith(p),
    (list,value)=>list.includes(value),JSON.parse)
  const bundleExpr=gate.split('      local_bundle: >-')[1].split('      reviewed:')[0].trim().slice(3,-2)
  const eligible=new Function('github','vars','steps','format','startsWith','contains','fromJSON','return !!('+bundleExpr+')')
  function bundle(g={},v={},overrides={}) {
    return eligible({...github,run_attempt:1,...g},{...vars,...v},
      {select:{outputs:{mac:'hosted',groups:'[]',bundle_roles:'["macos-arm64"]',bundle_ready:'true',...overrides}}},
      (_,b,h)=>b+':'+h,(s,p)=>s.startsWith(p),(list,value)=>list.includes(value),JSON.parse)
  }
  assert.equal(bundle(),true)
  for (const v of [{AXIOM_PR_MAC_POLICY:'hosted'},{AXIOM_APPLE_POOL:''},{AXIOM_APPLE_REVIEW:'stale:h'}])
    assert.equal(bundle({},v),false)
  for (const g of [{run_attempt:2},{actor:'other'},{triggering_actor:'other'},
      {event:{action:'opened',pull_request:{...pr,head:{repo:{full_name:'fork'},sha:'h'}}}}])
    assert.equal(bundle(g),false)
  assert.equal(bundle({},{},{mac:'headless'}),true)
  assert.equal(bundle({actor:'other'},{},{mac:'headless'}),false)
  assert.equal(bundle({},{AXIOM_APPLE_REVIEW:'stale:h'},{mac:'headless'}),false)
  for (const o of [{bundle_roles:'[]'},{bundle_ready:''}])
    assert.equal(bundle({},{},o),false)
  assert.equal(check(),true)
  assert.equal(check({}, {}, 'single', ['target_linux']),true)
  assert.equal(check({}, {}, 'single', ['target_linux','mac']),false)
  for (const mac of ['none','hosted','headless','']) assert.equal(check({}, {}, mac), false)
  assert.equal(check({},{AXIOM_MAC_POLICY:'hosted'}),false)
  assert.equal(check({sha:'1abc'},{AXIOM_MAC_POLICY:'auto'}),false)
  assert.equal(check({},{AXIOM_MAC_POLICY:'auto'}),true)
  assert.equal(check({},{AXIOM_PR_MAC_POLICY:'03'}),true)
  assert.equal(check({},{AXIOM_PR_MAC_POLICY:'bad'}),false)
  assert.equal(check({},{AXIOM_APPLE_POOL:''}),false)
  assert.equal(check({},{AXIOM_APPLE_REVIEW:'old:h'}),false)
  assert.equal(check({triggering_actor:'other'}),false)
  assert.equal(check({event:{action:'opened',pull_request:{...pr,head:{repo:{full_name:'fork'},sha:'h'}}}}),false)
  assert.equal(check({event:{action:'edited',changes:{},pull_request:pr}}),false)
  assert.equal((gate.match(/bundled: .*needs.classify.outputs.reviewed != 'true'/g)||[]).length,4)
})

test('actual hosted Mac conditions isolate each lane and stop dependent steps',()=>{
  const yaml=fs.readFileSync(require.resolve('../workflows/pr-mac.yml'),'utf8')
  const [header,body]=yaml.split('\n  verify:\n')[1].split('\n    steps:\n')
  const flags=[...header.matchAll(/^      (APPLE|HEADLESS|MACOS): \$\{\{ (.+) \}\}$/gm)]
  const steps=body.split(/^      - /m).slice(1).map(block=>({
    id:block.match(/\bid: (\w+)/)[1],
    condition:block.match(/^        if: >-\n((?:          [^\n]+\n)+)/m)?.[1].trim() ||
      block.match(/^        if: "?([^"\n]+)"?$/m)?.[1] || 'true',
  }))
  function execute(selected, simulator, failure, check_targets=false, explicit) {
    const roles=explicit ?? (selected.includes('apple') ?
      ['ios-arm64','adapter',...(simulator?['ios-simulator-arm64']:[])] : [])
    const inputs={selected:JSON.stringify(selected),simulator:String(simulator),check_targets,apple_targets:JSON.stringify(roles)}
    const env={}, results={}
    const success=()=>!Object.values(results).some(step=>step.outcome==='failure')
    const evaluate=expr=>new Function('env','steps','inputs','contains','fromJSON','cancelled','always','success',
      'return ('+expr+')')(env,results,inputs,(list,value)=>list.includes(value),JSON.parse,()=>false,()=>true,success)
    for (const [,key,expr] of flags) env[key]=String(evaluate(expr))
    for (const {id,condition} of steps) {
      const outcome=evaluate(condition) ? id===failure ? 'failure' : 'success' : 'skipped'
      results[id]={outcome}
    }
    return Object.keys(results).filter(k=>results[k].outcome==='success')
  }
  const roles=['mac_host','macos','apple','headless']
  for (let mask=1;mask<16;mask++) for (const sim of [true,false]) {
    const selected=roles.filter((_,i)=>mask & (1<<i))
    const expected=['checkout','requirements']
    if (mask & 1) expected.push('darwin')
    if (mask & 14) expected.push('python','node','tools')
    if (mask & 10) expected.push('native','native_upload')
    if (mask & 12) expected.push('schedule')
    if ((mask & 12) === 12 && sim) expected.push('early_device')
    if (mask & 4) {
      expected.push('device','device_upload','reference','adapter_node','workspace','adapter','adapter_upload')
      if (sim) expected.push('simulator','simulator_upload')
    }
    if (mask & 8) expected.push('consumer','download','install','server','build','tests')
    assert.deepEqual(execute(selected,sim).sort(),expected.sort(),selected.join(','))
    if (mask & 10) assert.deepEqual(execute(selected,sim,null,true).sort(),[...expected,'targets'].sort())
  }
  for (const failure of ['native','native_upload','consumer','early_device','download','install','server','build','schedule']) {
    const ran=execute(roles,true,failure,true)
    if (failure === 'native_upload') {
      assert.ok(ran.includes('tests') && ran.includes('simulator_upload') && !ran.includes('targets'))
      continue
    }
    if (failure === 'early_device') assert.ok(ran.includes('download') && !ran.includes('schedule'))
    assert.equal(ran.includes('diagnostic_simulator'),failure !== 'schedule')
    assert.equal(ran.includes('diagnostic_device'),['native','consumer'].includes(failure))
    assert.ok(!ran.includes('targets') && !ran.includes('device_upload') && !ran.includes('simulator_upload'))
    assert.ok(!ran.includes('tests') && ran.includes('adapter_upload') && ran.includes('requirements'))
  }
  // No late success receipt after a failed join. The diagnostic entry
  // checks launch markers so that it only builds previously untouched slices.
  const broken=execute(['macos','apple'],true,'native',true)
  assert.ok(!broken.includes('schedule') && !broken.includes('targets') && broken.includes('requirements'))
  assert.ok(broken.includes('diagnostic_device') && broken.includes('diagnostic_simulator'))
  assert.ok(!broken.includes('device_upload') && !broken.includes('simulator_upload'))
  const upload=execute(['macos','apple'],true,'native_upload',true)
  assert.ok(upload.includes('schedule') && upload.includes('device_upload') && upload.includes('simulator_upload'))
  assert.ok(!upload.includes('targets') && upload.includes('requirements'))
  for (const role of ['device','simulator']) {
    assert.ok(yaml.includes('run: python -m tools.ci.mac_schedule diagnostic '+role+'\n'))
  }
  for (const [role,steps] of [['ios-arm64',['schedule','device','device_upload']],
      ['ios-simulator-arm64',['schedule','simulator','simulator_upload']],
      ['adapter',['reference','adapter_node','workspace','adapter','adapter_upload']]]) {
    const ran=execute(['apple'],role==='ios-simulator-arm64',null,false,[role])
    assert.deepEqual(ran,['checkout','python','node','tools',...steps,'requirements'])
  }
  const failedDevice=execute(roles,true,'device')
  assert.ok(!failedDevice.includes('device_upload') && failedDevice.includes('simulator_upload') &&
    failedDevice.includes('tests'))
})

test('summary jobs expand exactly the requested iOS slices and adapter',()=>{
  const yaml=fs.readFileSync(require.resolve('../workflows/pr-gate.yml'),'utf8')
  const apple=yaml.split('\n  apple:\n')[1].split('\n  apple_adapter:\n')[0]
  const adapter=yaml.split('\n  apple_adapter:\n')[1].split('\n  macos:\n')[0]
  const enabled=job=>job.split('    if: ')[1].split('\n    permissions:')[0].replace(/^>-/,'').trim()
  const matrix=apple.split('        role: >-')[1].split('\n    uses:')[0].trim().slice(3,-2)
  const roles=['ios-arm64','ios-simulator-arm64','adapter','macos-arm64']
  for(let mask=0;mask<16;++mask){
    const targets=roles.filter((_,i)=>mask & (1<<i))
    const outputs={apple_targets:JSON.stringify(targets),simulator:String(!!(mask & 2))}
    const evaluate=(expr,result='success')=>new Function('needs','always','cancelled','contains','fromJSON','return ('+expr+')')(
      {classify:{outputs,result}},()=>true,()=>false,(list,value)=>list.includes(value),JSON.parse)
    for (const result of ['failure','cancelled']) {
      assert.equal(evaluate(enabled(apple),result),false)
      assert.equal(evaluate(enabled(adapter),result),false)
    }
    const scheduled=evaluate(enabled(apple)) ? evaluate(matrix) : []
    assert.deepEqual(scheduled,targets.filter(target=>target.startsWith('ios-')))
    assert.equal(evaluate(enabled(adapter)),targets.includes('adapter'))
  }
})
