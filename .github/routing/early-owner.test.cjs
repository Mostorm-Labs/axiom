const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const yaml = fs.readFileSync(require.resolve('../workflows/sdk-route.yml'),'utf8')
const script = yaml.split('          script: |\n')[1].split(/\n      - /)[0]
const AsyncFunction = Object.getPrototypeOf(async function(){}).constructor
const evaluate = new AsyncFunction('github','context','core','process',script)
const shadowJob = yaml.split('name: Bind admitted route and regression (shadow)')[1]
const shadowScript = shadowJob.split('          script: |\n')[1].split(/\n      - /)[0]
const evaluateShadow = new AsyncFunction('context','core','process',shadowScript)
const sha = 'a'.repeat(40), ref = 'refs/tags/v3.1.0'
const context = {repo:{owner:'Mostorm-Labs',repo:'axiom'},ref,sha,runId:42,actor:'luckievan',eventName:'push'}
const env = {ROLE:'owner-preflight', PROTECTED:'true', FORMAL:'true', POLICY:'hosted', CADENCE:'RELEASE',
  GITHUB_RUN_ATTEMPT:'1', GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+ref,
  CONTROL_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-route.yml@refs/heads/main', CONTROL_SHA:sha, PROOF:'',
  RUNNER_ENVIRONMENT:'github-hosted', RUNNER_OS:'Linux', RUNNER_ARCH:'X64', AXIOM_BUILD_NUMBER:'71'}
const run = {id:42,run_attempt:1,event:'push',path:'.github/workflows/sdk-preview-release.yml',head_sha:sha,
  head_branch:'v3.1.0',repository:{id:1306396623},head_repository:{id:1306396623},
  actor:{login:'luckievan'},triggering_actor:{login:'luckievan'},status:'in_progress',run_number:71}
async function execute(changes={}, runChanges={}, commit=sha) {
  const outputs={}
  const github={rest:{actions:{getWorkflowRun:async()=>({data:{...run,...runChanges}})},
    repos:{getCommit:async()=>({data:{sha:commit}})}}}
  await evaluate(github,context,{setOutput:(key,value)=>outputs[key]=value},{env:{...env,...changes}})
  return outputs
}
test('early owner selects only a read-only hosted coordinator',async()=>{
  assert.deepEqual(await execute(),{owner:'hosted',policy:'hosted',selector:'"ubuntu-24.04"'})
  assert.equal((yaml.match(/inputs\.role != 'owner' && inputs\.role != 'owner-preflight'/g)||[]).length,3)
})
test('conformance accepts any exact protected version only with same-run proof',async()=>{
  const proof=['common',42,1,sha,ref].join(':')
  assert.deepEqual(await execute({ROLE:'g0',PROOF:proof}),{})
  await assert.rejects(execute({ROLE:'g0',PROOF:''}))
})
test('invalid source, protection, proof or run cannot route',async()=>{
  for (const change of [{PROOF:'forged'},{PROTECTED:'false'},{CONTROL_SHA:'b'.repeat(40)},
    {AXIOM_BUILD_NUMBER:'72'},{ROLE:'g0'}, {GITHUB_RUN_ATTEMPT:'2'}])
    await assert.rejects(execute(change))
  await assert.rejects(execute({}, {}, 'b'.repeat(40)))
  await assert.rejects(execute({}, {status:'completed'}))
})
test('trusted owner routing is independent of regression and cannot authorize signing',()=>{
  const workflow=fs.readFileSync(require.resolve('../workflows/sdk-execute.yml'),'utf8')
  const owner=workflow.split('\n  mac-owner:\n')[1].split('\n  build:\n')[0]
  assert.match(owner,/needs: identity/)
  assert.match(owner,/owner-preflight/)
  assert.doesNotMatch(owner,/needs\.regression-proof/)
  assert.match(workflow,/\(github.event_name != 'push' \|\| needs.identity.outputs.apple == '03'\)/)
  assert.match(workflow,/needs: \[identity, mac-owner, build, build-windows, validate-windows, windows-relay, native-sdk, apple-relay, release-conformance, release-semantic, protocol-candidate, protocol-check, regression-proof\]/)
})
test('admitted shadow route requires the same-run regression for conformance',async()=>{
  assert.ok(yaml.indexOf('Verify hosted route source and admission (shadow)') <
            yaml.indexOf('Bind admitted route and regression (shadow)'))
  const outputs={}
  const core={setOutput:(key,value)=>outputs[key]=value}
  const values={ROLE:'owner-preflight',CADENCE:'RELEASE',FORMAL:'true',POLICY:'hosted',PROOF:'',GITHUB_RUN_ATTEMPT:'1'}
  await evaluateShadow(context,core,{env:values})
  assert.deepEqual(outputs,{owner:'hosted',policy:'hosted',selector:'"ubuntu-24.04"'})
  const proof=['common',42,1,sha,ref].join(':')
  await evaluateShadow(context,core,{env:{...values,ROLE:'g0',PROOF:proof}})
  await evaluateShadow(context,core,{env:{...values,ROLE:'g0',GITHUB_RUN_ATTEMPT:'2',PROOF:proof.replace(':1:',':2:')}})
  await assert.rejects(evaluateShadow(context,core,{env:{...values,ROLE:'g0',GITHUB_RUN_ATTEMPT:'2',PROOF:proof}}))
  for (const change of [{ROLE:'g0'}, {ROLE:'g0',PROOF:proof.replace(':1:',':2:')},
    {FORMAL:'false'}, {POLICY:'02'}, {ROLE:'unsupported'}])
    await assert.rejects(evaluateShadow(context,core,{env:{...values,...change}}))
})
