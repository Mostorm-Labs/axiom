const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const yaml = fs.readFileSync(require.resolve('../workflows/sdk-execute.yml'), 'utf8')
const job = yaml.split('\n  credentials:\n')[1].split('\n  identity:\n')[0]
const condition = job.split('    if: >-\n')[1].split(/\n    \S/)[0]
  .replace(/needs\.([\w-]+)/g, "needs['$1']")
const evaluate = new Function('github','vars','inputs','needs','cancelled','startsWith',`return (${condition})`)

function check(shadow, legacy, automatic, event='push', cancelled=false) {
  return evaluate({event_name:event,ref:'refs/tags/v3.1.0',event:{inputs:{}}}, {AXIOM_RELEASE_SHADOW:shadow?'true':'false'},
    {}, {source:{result:legacy}, 'source-auto':{result:automatic}}, ()=>cancelled,(a,b)=>a.startsWith(b))
}

test('automatic identity waits for admitted source and rejects failure or cancellation',()=>{
  assert.equal(check(true, 'skipped', 'success'),true)
  for (const result of ['failure','cancelled','skipped']) assert.equal(check(true, 'success', result),false)
  assert.equal(check(true, 'skipped', 'success','push',true),false)
})
test('legacy source and manual paths stay independent of the shadow source',()=>{
  assert.equal(check(false,'success','skipped'),false)
  assert.equal(check(true,'success','skipped','workflow_dispatch'),true)
  for (const result of ['failure','cancelled','skipped']) assert.equal(check(false,result,'success','workflow_dispatch'),false)
})
