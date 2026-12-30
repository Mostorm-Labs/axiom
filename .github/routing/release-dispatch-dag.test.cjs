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
function evaluate(expression, {github, inputs, vars, needs}) {
  const run=new Function('github','inputs','vars','needs','cancelled','always','startsWith','contains','fromJSON',
    'return !!('+expression+')')
  return run(github,inputs,vars,needs,()=>false,()=>true,(a,b)=>a.startsWith(b),(a,b)=>a.includes(b),JSON.parse)
}
const sha='a'.repeat(40)
const ref='refs/tags/v3.1.0'
const github={event_name:'workflow_dispatch',event:{inputs:{publish_release:'true',reviewed_sha:sha},repository:{private:true}},
  ref,sha,workflow_sha:sha,repository:'Mostorm-Labs/axiom',repository_id:'1306396623',actor:'alice',
  triggering_actor:'alice',ref_protected:false,run_attempt:2}
const inputs={publish_release:true,reviewed_sha:sha,protocol_validate:false,protocol_publish:false,
  browser_probe_only:false,web_preview:'off'}
const vars={AXIOM_RELEASE_SHADOW:'true',AXIOM_AUTO_RELEASE_ENABLE:'true'}
const success={result:'success',outputs:{}}
const needs={source:{result:'skipped'},'source-auto':success,credentials:{...success,outputs:{admission:'proof'}},
  identity:{...success,outputs:{recipient:'public',target:'hosted',apple:'03',include_mcp:'false',direct:'true'}},
  'mac-owner':{...success,outputs:{owner:'hosted',selector:'"ubuntu-24.04"',policy:'hosted'}},
  build:{...success,outputs:{web_packet:'1:abc'}},'build-windows':{...success,outputs:{windows_packet:'2:abc'}},
  'native-sdk':{...success,outputs:{apple_packet:'3:abc'}},'regression-proof':success,'release-conformance':success,
  'protocol-candidate':success, 'protocol-check':{result:'skipped'}, 'release-semantic':{result:'skipped'},
  'windows-relay':{result:'skipped'},'apple-relay':{result:'skipped'},'validate-windows':{result:'skipped'},
  handoff:{...success,outputs:{proof:'proof'}},'verify-release':{...success,outputs:{metadata:'4:abc'}},
  'cleanup-delivery':success,'round-shadow':success}

test('authorized new Build follows the automatic tag DAG without protected-ref flag',()=>{
  const context={github,inputs,vars,needs}
  for (const name of ['credentials','identity','mac-owner','build','build-windows','native-sdk','handoff',
                      'verify-release','cleanup-delivery','round-shadow']) {
    assert.equal(evaluate(job('sdk-execute',name),context),true,name)
  }
})
test('failed source, cancelled regression or missing same-run handoff stop dependent jobs',()=>{
  const failed={...needs,'source-auto':{result:'failure'}}
  assert.equal(evaluate(job('sdk-execute','credentials'),{github,inputs,vars,needs:failed}),false)
  const stopped={...needs,'regression-proof':{result:'cancelled'}}
  assert.equal(evaluate(job('sdk-execute','handoff'),{github,inputs,vars,needs:stopped}),false)
  const missing={...needs,handoff:{result:'failure',outputs:{}}}
  assert.equal(evaluate(job('sdk-execute','verify-release'),{github,inputs,vars,needs:missing}),false)
})
