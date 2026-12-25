const assert = require('node:assert/strict')
require('./release-mac.test.cjs')
const test = require('node:test')
const fs = require('node:fs')
const path = require('node:path')
const yaml = fs.readFileSync(path.resolve(__dirname, '../../../.github/workflows/rn-sdk-release.yml'), 'utf8')
const script = yaml.split('      - &parent\n')[1].split('          script: |\n')[1].split('      - name: Verify release Mac before checkout')[0]
const AsyncFunction = Object.getPrototypeOf(async function () {}).constructor
const run = new AsyncFunction('github','context','process','core','AbortSignal','setTimeout','globalThis',script)
const parent = {id:42,path:'.github/workflows/rn-sdk-release.yml',status:'in_progress',conclusion:null,head_sha:'abc',
  repository:{id:1306396623},head_repository:{id:1306396623},head_branch:'main',
  run_attempt:1,actor:{login:'trusted'},triggering_actor:{login:'trusted'},event:'workflow_dispatch',run_number:2}

async function simulate(sequence, patch={}, env={}, inputs={}) {
  const warnings = [], delays = [], bounds = []
  let calls = 0
  async function transport(url, options) {
    assert.equal(options.method,'GET')
    const item = sequence.shift()
    if (typeof item === 'number') return {status:item}
    if (item && typeof item === 'object') return {status:200, data:item}
    if (item === 'deadline') options.signal.aborted = true
    throw Object.assign(Error('PRIVATE'), {cause:{code:item}})
  }
  const github = {request:{endpoint:{DEFAULTS:{request:{fetch:transport}}}},rest:{actions:{
    async getWorkflowRun({run_id, request}) {
      calls++
      assert.equal(run_id,Number(context.payload.inputs.parent))
      let response
      try {
        response = await request.fetch('PRIVATE',{method:'GET',signal:request.signal})
      } catch {
        throw Object.assign(Error('PRIVATE'),{status:500,request:{headers:{authorization:'PRIVATE'}}})
      }
      if (response.status !== 200) throw Object.assign(Error('PRIVATE'),{response,status:response.status})
      return {data:{...parent,...patch,...response.data}}
    }
  }}}
  const context = {sha:inputs.tag || 'abc',payload:{inputs:{parent:'42',role:'local-test',lane:'local',build:'0',...inputs}}}
  const process = {env:{TRUSTED:'trusted',GITHUB_REF_NAME:'main',RUNNER_NAME:'mac-ci-arm64-02',RUNNER_OS:'macOS',
    RUNNER_ARCH:'ARM64',ENVIRONMENT:'self-hosted',...env}}
  let failure
  try {
    await run(github,context,process,{warning:w=>warnings.push(w)},
      {timeout:ms=>{bounds.push(ms);return {aborted:false}}},(fn,ms)=>{delays.push(ms);fn()}, {})
  } catch (e) { failure = e.message }
  assert.doesNotMatch(JSON.stringify([warnings,failure]), /PRIVATE|authorization|headers/i)
  assert.deepEqual(bounds,Array(calls).fill(6000))
  return {warnings,delays,calls,failure}
}

test('transport reset then success, preserving parent identity',async()=>{
  const r = await simulate(['ECONNRESET',200])
  assert.equal(r.failure,undefined)
  assert.equal(r.calls,2)
  assert.deepEqual(r.delays,[500])
  assert.match(r.warnings[0],/attempt=1 type=client code=ECONNRESET retry=true/)
})
test('Gin may proceed from the parent check to the numeric assignment check',async()=>{
  const r = await simulate([200],{}, {RUNNER_NAME:'mac-ci-arm64-03-Gin'})
  assert.equal(r.failure,undefined)
  assert.equal(r.calls,1)
})
test('bounded timeouts and transient failure exhaustion',async()=>{
  const r = await simulate(['deadline','EAI_AGAIN','ETIMEDOUT',200])
  assert.equal(r.calls,3)
  assert.deepEqual(r.delays,[500,1000])
  assert.equal(r.failure,'Parent GET failed')
  assert.match(r.warnings[2],/retry=false/)
})
test('real HTTP responses and unclassified failures never retry',async()=>{
  for (const item of [401,403,404,429,500,503,'CERT_HAS_EXPIRED','PRIVATE',undefined]) {
    const r = await simulate([item,200])
    assert.equal(r.calls,1)
    assert.equal(r.failure,'Parent GET failed')
    assert.ok(r.warnings[0].includes(typeof item === 'number' ? 'type=http-'+item : 'type=client code=unknown'))
  }
})
test('parent or host mismatch after recovery blocks without further reads',async()=>{
  for (const patch of [{head_sha:'old'},{head_branch:'fork'},{head_repository:{id:1}},{run_attempt:2},{path:'other'},{actor:{login:'other'}},{status:'completed'}]) {
    const r = await simulate(['EAI_AGAIN',200,200],patch)
    assert.equal(r.calls,2)
    assert.equal(r.failure,'Parent mismatch')
  }
  const r = await simulate([200,200],{}, {RUNNER_NAME:'wrong'})
  assert.equal(r.calls,1)
  assert.equal(r.failure,'Unexpected execution host')
})

// Build 233 metadata. The old step did not log the parent response, so
// status transitions below are simulated, not a recording of the failed GET.
const release = {id:51698550239,path:'.github/workflows/sdk-preview-release.yml',
  head_sha:'75df0b1e6994643db5e289f9478b7d6356fd6149',head_branch:'v2.10.0',event:'push',
  run_number:233,actor:{login:'luckievan'},triggering_actor:{login:'luckievan'}}
const hosted = {GITHUB_REF_NAME:'v2.10.0',TRUSTED:'luckievan',ENVIRONMENT:'github-hosted',
  RUNNER_NAME:'GitHub Actions 1000029272'}
const inputs = {parent:'51698550239',tag:release.head_sha,role:'g0',lane:'hosted',build:'233'}
const queued = {status:'queued'}

test('only a matching active parent releases the hosted child after aggregate status lag',async()=>{
  const ready = await simulate([200],release,hosted,inputs)
  assert.equal(ready.failure,undefined)
  assert.deepEqual(ready.delays,[])
  const r = await simulate([...Array(10).fill(queued),200],release,hosted,inputs)
  assert.equal(r.failure,undefined)
  assert.equal(r.calls,11)
  assert.deepEqual(r.delays,Array(10).fill(10000))
  assert.match(r.warnings[0],/queued/)
  const stalled = await simulate([...Array(13).fill(queued),200],release,hosted,inputs)
  assert.equal(stalled.failure,'Parent mismatch')
  assert.equal(stalled.calls,13)
  assert.equal(stalled.delays.length,12)
})
test('reject changed binding or terminal parent even while waiting, without disclosing values',async()=>{
  for (const invalid of [{id:1},{repository:{id:1}},{head_repository:{id:1}},{event:'pull_request'},
    {run_number:85},{run_attempt:2},{actor:{login:'PRIVATE'}},{triggering_actor:{login:'other'}},
    {actor:null},{triggering_actor:null},{head_branch:'other'},{head_sha:'other'},{path:'other'},{conclusion:'cancelled'}]) {
    for (const sequence of [[{...queued,...invalid},200],[queued,invalid,200]]) {
      const count = sequence.length - 1
      const r = await simulate(sequence,release,hosted,inputs)
      assert.equal(r.failure,'Parent mismatch')
      assert.equal(r.calls,count)
      assert.match(r.warnings.at(-1),/field=/)
    }
  }
  for (const status of ['completed','waiting','cancelled',undefined]) {
    const r = await simulate([queued,{status},200],release,hosted,inputs)
    assert.equal(r.failure,'Parent mismatch')
    assert.equal(r.calls,2)
  }
  const forbidden = await simulate([queued,403,200],release,hosted,inputs)
  assert.equal(forbidden.failure,'Parent GET failed')
  assert.equal(forbidden.calls,2)
  const wrongHost = await simulate([queued,200],release,{...hosted,RUNNER_ARCH:'X64'},inputs)
  assert.equal(wrongHost.failure,'Unexpected execution host')
})
