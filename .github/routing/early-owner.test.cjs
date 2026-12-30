const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const yaml = fs.readFileSync(require.resolve('../workflows/sdk-route.yml'),'utf8')
const script = yaml.split('          script: |\n')[1].split('\n      - if: inputs.role')[0]
const AsyncFunction = Object.getPrototypeOf(async function(){}).constructor
const evaluate = new AsyncFunction('github','context','core','process',script)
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
})
test('invalid source, protection, proof or run cannot route',async()=>{
  for (const change of [{PROOF:'forged'},{PROTECTED:'false'},{CONTROL_SHA:'b'.repeat(40)},
    {AXIOM_BUILD_NUMBER:'72'},{ROLE:'g0'}, {GITHUB_RUN_ATTEMPT:'2'}])
    await assert.rejects(execute(change))
  await assert.rejects(execute({}, {}, 'b'.repeat(40)))
  await assert.rejects(execute({}, {status:'completed'}))
})
test('early route remains opt-in and cannot authorize producers',()=>{
  const workflow=fs.readFileSync(require.resolve('../workflows/sdk-execute.yml'),'utf8')
  const early=workflow.split('\n  mac-owner-early:\n')[1].split('\n  # Select once')[0]
  assert.match(early,/AXIOM_RELEASE_SHADOW == 'true'/)
  assert.match(early,/needs: identity/)
  assert.doesNotMatch(early,/actions: write|contents: write|secrets\./)
  assert.match(workflow,/mac-owner:\n    needs: \[identity, regression-proof\]/)
})
