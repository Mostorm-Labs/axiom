const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const yaml = fs.readFileSync(require.resolve('../workflows/sdk-execute.yml'), 'utf8')
const job = yaml.split('\n  regression-proof:\n')[1].split('\n  release-conformance:\n')[0]
const script = job.split('          script: |\n')[1]
const evaluate = new (Object.getPrototypeOf(async function(){}).constructor)('github', 'context', 'process', script)
const sha = 'a'.repeat(40), advanced = 'b'.repeat(40), ref = 'refs/tags/v3.1.0'
const context = {repo:{owner:'Mostorm-Labs', repo:'axiom'}, ref, sha, runId:42, eventName:'push'}
const proof = ['common',42,1,sha,ref].join(':')

async function run({tag=sha, main=sha, shadow='false', result='success', evidence=proof,
  comparison={status:'ahead', base_commit:{sha}, merge_base_commit:{sha}}}={}) {
  const github = {rest:{repos:{
    getCommit:async ({ref})=>({data:{sha:ref === context.ref ? tag : main}}),
    compareCommitsWithBasehead:async()=>({data:comparison})
  }}}
  await evaluate(github, context, {env:{FORMAL:'true', RESULT:result, PROOF:evidence,
    GITHUB_RUN_ATTEMPT:'1', SHADOW:shadow}})
}

test('only the admitted shadow path accepts an unchanged tag behind main', async()=>{
  await run()
  await run({main:advanced, shadow:'true'})
  await assert.rejects(run({main:advanced}))
  await assert.rejects(run({main:advanced, shadow:'true', comparison:{status:'diverged',
    base_commit:{sha}, merge_base_commit:{sha}}}))
  await assert.rejects(run({main:advanced, shadow:'true', comparison:{status:'ahead',
    base_commit:{sha}, merge_base_commit:{sha:advanced}}}))
})

test('moved tags, stale proofs and failed or cancelled regression stop the gate', async()=>{
  for (const change of [{tag:advanced}, {evidence:''}, {evidence:proof.replace(':1:', ':2:')},
    {result:'failure'}, {result:'cancelled'}]) await assert.rejects(run(change))
})
