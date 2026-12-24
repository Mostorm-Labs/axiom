const assert = require('node:assert/strict')
require('./release-mac.test.cjs')
const test = require('node:test')
const fs = require('node:fs')
const path = require('node:path')
const yaml = fs.readFileSync(path.resolve(__dirname, '../../../.github/workflows/rn-sdk-release.yml'), 'utf8')
const script = yaml.split('      - &parent\n')[1].split('          script: |\n')[1].split('      - name: Verify release Mac before checkout')[0]
const AsyncFunction = Object.getPrototypeOf(async function () {}).constructor
const run = new AsyncFunction('github','context','process','core','AbortSignal','setTimeout','globalThis',script)
const parent = {path:'.github/workflows/rn-sdk-release.yml',status:'in_progress',head_sha:'abc',
  repository:{id:1306396623},head_repository:{id:1306396623},head_branch:'main',
  run_attempt:1,actor:{login:'trusted'},triggering_actor:{login:'trusted'},event:'workflow_dispatch',run_number:2}

async function simulate(sequence, patch={}, env={}) {
  const warnings = [], delays = [], bounds = []
  let calls = 0
  async function transport(url, options) {
    assert.equal(options.method,'GET')
    const item = sequence.shift()
    if (typeof item === 'number') return {status:item}
    if (item === 'deadline') options.signal.aborted = true
    throw Object.assign(Error('PRIVATE'), {cause:{code:item}})
  }
  const github = {request:{endpoint:{DEFAULTS:{request:{fetch:transport}}}},rest:{actions:{
    async getWorkflowRun({run_id, request}) {
      calls++
      assert.equal(run_id,42)
      let response
      try {
        response = await request.fetch('PRIVATE',{method:'GET',signal:request.signal})
      } catch {
        throw Object.assign(Error('PRIVATE'),{status:500,request:{headers:{authorization:'PRIVATE'}}})
      }
      if (response.status !== 200) throw Object.assign(Error('PRIVATE'),{response,status:response.status})
      return {data:{...parent,...patch}}
    }
  }}}
  const context = {sha:'abc',payload:{inputs:{parent:'42',role:'local-test',lane:'local',build:'0'}}}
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
