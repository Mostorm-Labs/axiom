const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')

function job(file, name) {
  const text=fs.readFileSync(require.resolve('../workflows/'+file+'.yml'),'utf8')
  const block=text.split('\n  '+name+':\n')[1]?.split(/\n  (?=\S)/)[0]
  assert.ok(block, 'missing job '+name)
  const match=block.match(/^    if: >-\n((?:      .*\n)+)/m)
  assert.ok(match, 'missing job predicate '+name)
  return match[1].trim().replace(/needs\.([\w-]+)/g, "needs['$1']")
}
function evaluate(expression, {github, inputs, vars, needs, cancelled: isCancelled=false, skippedAncestor=false}) {
  // GitHub applies an implicit success() when no status-check function appears.
  if (skippedAncestor && !/\b(?:always|cancelled|success|failure)\(\)/.test(expression)) return false
  const run=new Function('github','inputs','vars','needs','cancelled','always','startsWith','contains','fromJSON',
    'format','return !!('+expression+')')
  return run(github,inputs,vars,needs,()=>isCancelled,()=>true,(a,b)=>a.startsWith(b),(a,b)=>a.includes(b),JSON.parse, (v,...args)=>v.replace(/\{(\d+)\}/g,(_,i)=>String(args[Number(i)])))
}
const sha='a'.repeat(40)
const ref='refs/tags/v3.1.0'
const github={event_name:'workflow_dispatch',event:{inputs:{publish_release:'true',reviewed_sha:sha},repository:{private:true}},
  ref,sha,workflow_sha:sha,repository:'Mostorm-Labs/axiom',repository_id:'1306396623',actor:'alice',
  triggering_actor:'alice',ref_protected:false,run_attempt:2}
const inputs={publish_release:true,reviewed_sha:sha,protocol_validate:false,protocol_publish:false,
  browser_probe_only:false,web_preview:'off'}
const vars={}
const success={result:'success',outputs:{}}
const needs={source:{result:'skipped'},'source-auto':success,'source-gate':success,credentials:{...success,outputs:{admission:'proof'}},
  identity:{...success,outputs:{recipient:'public',target:'hosted',apple:'03',include_mcp:'false',direct:'true'}},
  'mac-owner':{...success,outputs:{owner:'hosted',selector:'"ubuntu-24.04"',policy:'hosted'}},
  build:{...success,outputs:{web_packet:'1:abc'}},'build-windows':{...success,outputs:{windows_packet:'2:abc'}},
  'native-sdk':{...success,outputs:{apple_packet:'3:abc'}},'regression-proof':success,'release-conformance':success,
  'protocol-candidate':success, 'protocol-check':{result:'skipped'}, 'release-semantic':{result:'skipped'},
  'windows-relay':{result:'skipped'},'apple-relay':{result:'skipped'},'validate-windows':{result:'skipped'},
  handoff:{...success,outputs:{proof:'proof'}},'verify-release':{...success,outputs:{metadata:'4:abc'}},
  'cleanup-delivery':success,'round-shadow':success, sdk:{...success,outputs:{release_ready:'true',release_metadata:'4:abc'}}}

test('authorized new Build follows the automatic tag DAG without protected-ref flag',()=>{
  const context={github,inputs,vars,needs}
  for (const name of ['credentials','identity','mac-owner','build','build-windows','native-sdk','handoff',
                      'verify-release','cleanup-delivery','round-shadow','auto-ready']) {
    assert.equal(evaluate(job('sdk-execute',name),context),true,name)
  }
  assert.equal(evaluate(job('sdk-preview-release','publish-auto'),context),true)
})
test('read admission only accepts the trusted tag route',()=>{
  const run=patch=>evaluate(job('sdk-preview-release','shadow-admission'),{github:{...github,...patch},inputs,vars,needs})
  assert.equal(run({}),true)
  assert.equal(run({event_name:'push'}),true)
  for (const bad of [{event_name:'pull_request'},{ref:'refs/heads/main'},{repository:'fork/axiom'},
                     {repository_id:'1'},{run_attempt:0},
                     {event:{...github.event,inputs:{publish_release:'true',reviewed_sha:'b'.repeat(40)}}}])
    assert.equal(run(bad),false)
})

test('push and manual tag survive only the intended optional source skip',()=>{
  for (const [event_name,releaseInputs] of [['push',{}],['workflow_dispatch',inputs]]) {
    const event={...github,event_name}
    const context={github:event,inputs:{browser_probe_only:false,web_preview:'off',...releaseInputs},vars,needs,skippedAncestor:true}
    for (const name of ['identity','full-regression','release-conformance','protocol-candidate'])
      assert.equal(evaluate(job('sdk-execute',name),context),true,event_name+' '+name)
    for (const [name,dependency] of [['identity','credentials'],['full-regression','identity'],
        ['release-conformance','regression-proof'],['protocol-candidate','mac-owner']]) {
      for (const result of ['failure','cancelled','skipped'])
        assert.equal(evaluate(job('sdk-execute',name),{...context,needs:{...needs,[dependency]:{result,outputs:{}}}}),false,name+' '+result)
      assert.equal(evaluate(job('sdk-execute',name),{...context,cancelled:true}),false,name+' cancelled')
    }
    assert.equal(evaluate(job('sdk-execute','identity'),{...context,needs:{...needs,credentials:{result:'success',outputs:{admission:''}}},github:{...event,actor:'luckievan'}}),false)
  }
})

test('formal completion guards run for skipped jobs but never on cancellation',()=>{
  for(const [file,name] of [['sdk-execute','auto-release-sentinel'],['sdk-preview-release','release-complete']]) {
    const context={github:{...github,event_name:'push'},inputs:{},vars,needs,skippedAncestor:true}
    assert.equal(evaluate(job(file,name),context),true,name)
    assert.equal(evaluate(job(file,name),{...context,cancelled:true}),false,name+' cancelled')
    assert.equal(evaluate(job(file,name),{...context,github:{...github,ref:'refs/heads/main'}}),false,name+' branch')
  }
})

test('failed source, cancelled regression or missing same-run handoff stop dependent jobs',()=>{
  const failed={...needs,'source-auto':{result:'failure'}}
  assert.equal(evaluate(job('sdk-execute','credentials'),{github,inputs,vars,needs:failed}),false)
  assert.equal(evaluate(job('sdk-execute','credentials'),{github,inputs,vars,needs:{...needs,source:{result:'failure'}}}),false)
  assert.equal(evaluate(job('sdk-execute','credentials'),{github,inputs,vars,needs:{...needs,source:{result:'cancelled'}}}),false)
  const stopped={...needs,'regression-proof':{result:'cancelled'}}
  assert.equal(evaluate(job('sdk-execute','handoff'),{github,inputs,vars,needs:stopped}),false)
  const missing={...needs,handoff:{result:'failure',outputs:{}}}
  assert.equal(evaluate(job('sdk-execute','verify-release'),{github,inputs,vars,needs:missing}),false)
  assert.equal(evaluate(job('sdk-execute','verify-release'),{github,inputs,vars,needs:{...needs,handoff:{result:'success',outputs:{proof:''}}}}),false)
  for (const dependency of ['identity','regression-proof','build','native-sdk','mac-owner','build-windows','release-conformance','protocol-candidate']) {
    for (const result of ['failure','cancelled','skipped'])
      assert.equal(evaluate(job('sdk-execute','handoff'),{github,inputs,vars,needs:{...needs,[dependency]:{result,outputs:{}}}}),false,dependency+' '+result)
  }
})

test('tag push and retry reach publication only after all required proofs',()=>{
  for (const version of ['2.12.3','3.0.0','3.1.0']) {
    for (const event_name of ['push','workflow_dispatch']) {
      const candidate={...github,event_name,ref:'refs/tags/v'+version}
      const context={github:candidate,inputs,vars:{},needs}
      assert.equal(evaluate(job('sdk-execute','auto-ready'),context),true,version+' '+event_name)
      assert.equal(evaluate(job('sdk-preview-release','publish-auto'),context),true,version+' '+event_name)
      for (const missing of ['identity','verify-release','cleanup-delivery','round-shadow']) {
        assert.equal(evaluate(job('sdk-execute','auto-ready'),{...context,needs:{...needs,[missing]:{result:'failure',outputs:{}}}}),false,missing)
      }
    }
  }
  for (const failure of [{result:'failure',outputs:{}},{result:'success',outputs:{release_ready:'false',release_metadata:'4:abc'}},{result:'success',outputs:{release_ready:'true',release_metadata:''}}])
    assert.equal(evaluate(job('sdk-preview-release','publish-auto'),{github,inputs,vars,needs:{...needs,sdk:failure}}),false)
  assert.equal(evaluate(job('sdk-execute','build-windows'),{github:{...github,triggering_actor:'bob'},inputs,vars:{},needs}),true)
  const wrong={...github,ref:'refs/heads/evil'}
  assert.equal(evaluate(job('sdk-preview-release','publish-auto'),{github:wrong,inputs,vars:{},needs}),false)
  const wrongSha={...github,event:{...github.event,inputs:{...github.event.inputs,reviewed_sha:'b'.repeat(40)}}}
  assert.equal(evaluate(job('sdk-preview-release','publish-auto'),{github:wrongSha,inputs,vars:{},needs}),false)
})

test('notification requires the same verified build and a completed publisher',()=>{
  const publisher={result:'success',outputs:{release_id:'17',manifest_digest:'d'.repeat(64)}}
  const ready={...needs,'publish-auto':publisher}
  const run=patch=>evaluate(job('sdk-preview-release','notify-auto'),{github,inputs,vars,needs:{...ready,...patch}})
  assert.equal(run({}),true)
  for(const bad of [{result:'failure',outputs:{}},{result:'success',outputs:{release_id:'',manifest_digest:'d'.repeat(64)}},
                    {result:'success',outputs:{release_id:'17',manifest_digest:''}}])
    assert.equal(run({'publish-auto':bad}),false)
  assert.equal(run({sdk:{result:'failure',outputs:{}}}),false)
  assert.equal(run({sdk:{result:'success',outputs:{release_ready:'false'}}}),false)
})

test('native retry reaches only the intended 03 producer and rejects wrong identity',()=>{
  const context={github:{...github,run_number:17,triggering_actor:'bob'},
    inputs:{owner:'hosted',target:'03',recipient:'public',reviewed_sha:sha,release_build_number:'17',role:'',lane:''},vars:{},needs}
  assert.equal(evaluate(job('rn-execute','native'),context),true)
  assert.equal(evaluate(job('rn-execute','native'),{...context,skippedAncestor:true}),true)
  assert.equal(evaluate(job('rn-execute','native'),{...context,cancelled:true}),false)
  for (const result of ['failure','cancelled','skipped'])
    assert.equal(evaluate(job('rn-execute','native'),{...context,needs:{...needs,'source-gate':{result}}}),false)
  for (const patch of [{target:'02'},{recipient:''},{reviewed_sha:'b'.repeat(40)},{release_build_number:'18'}])
    assert.equal(evaluate(job('rn-execute','native'),{...context,inputs:{...context.inputs,...patch}}),false)
  assert.equal(evaluate(job('rn-execute','native'),{...context,github:{...context.github,event_name:'pull_request'}}),false)
})

test('retry checks out the exact candidate before validating handoff receipts',()=>{
  const text=fs.readFileSync(require.resolve('../workflows/sdk-execute.yml'),'utf8')
  const handoff=text.split('\n  handoff:\n')[1].split('\n  verify-release:\n')[0]
  const candidate=handoff.indexOf('python3 -m tools.release.candidate')
  const checkout=handoff.indexOf('      - if: github.event_name == \'push\' || (startsWith')
  assert.ok(checkout > 0 && checkout < candidate)
  const block=handoff.slice(checkout,candidate)
  assert.match(block,/ref: \$\{\{ github.sha \}\}/)
  assert.match(block,/github.event.inputs.reviewed_sha == github.sha/)
})
