const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const text = fs.readFileSync(path.join(__dirname, '../workflows/ci01-handoff-probe.yml'), 'utf8')
const code = text.split('          script: |\n')[1].split('\n').map(line => line.slice(12)).join('\n')
const AsyncFunction = Object.getPrototypeOf(async function(){}).constructor
const execute = new AsyncFunction('github', 'context', 'core', 'process', 'require', code)

function fixture() {
  const sha = 'a'.repeat(40), source = '2a4f924e428a9a9b272a37d6e58c8d686689f4f4'
  const ctx = {repo:{owner:'Mostorm-Labs',repo:'axiom'}, sha, eventName:'workflow_dispatch',
    ref:'refs/heads/main', actor:'luckievan', runId:42,
    payload:{repository:{id:1306396623}, sender:{id:136231429}, inputs:{reviewed_sha:sha}}}
  const env = {SystemRoot:'C:\\Windows', ProgramFiles:'C:\\Program Files', RUNNER_TEMP:'C:\\runner-temp',
    TEMP:'C:\\temp', TMP:'C:\\temp', GITHUB_RUN_ID:'42', GITHUB_TRIGGERING_ACTOR:'luckievan',
    GITHUB_REF_PROTECTED:'true', GITHUB_RUN_ATTEMPT:'1', GITHUB_WORKFLOW_SHA:sha,
    RUNNER_NAME:'windows-ci-01', RUNNER_ENVIRONMENT:'self-hosted', RUNNER_OS:'Windows', RUNNER_ARCH:'X64',
    GH_TOKEN:'never-forward', AXIOM_NPM_TOKEN:'never-forward'}
  const job = {name:'Classify CI-01 handoff', status:'in_progress', runner_id:464, runner_name:'windows-ci-01',
    runner_group_name:'windows-build-signing', run_id:42, run_attempt:1, head_sha:sha,
    labels:['self-hosted','Windows','X64','build','windows-ci-01']}
  const state = {main:sha, target:source, fileHash:'918600d193699acdf2e419c02a6fa5aef926c59b', job,
    calls:[], logs:[], failures:[]}
  const github = {rest:{git:{
    getRef:async ({ref}) => ({data:{object:ref === 'heads/main' ? {sha:state.main} : {type:'tag',sha:'b'.repeat(40)}}}),
    getTag:async () => ({data:{tag:'v2.12.5',object:{type:'commit',sha:state.target}}})},
    repos:{compareCommitsWithBasehead:async () => ({data:{status:'ahead',base_commit:{sha:source},merge_base_commit:{sha:source}}}),
      getContent:async ({path:requested}) => {
        const value = Buffer.from(requested.endsWith('handoff-bootstrap.cjs') ?
          "module.exports.execute=(...args)=>require('fixture').execute(...args)" :
          requested.endsWith('.py') ? 'probe' : 'original')
        return {data:{type:'file',encoding:'base64',size:value.length,content:value.toString('base64'),sha:state.fileHash}}
      }}, actions:{listJobsForWorkflowRunAttempt(){}}},
    paginate:async () => [state.job]}
  const core = {info:value=>state.logs.push(value), setFailed:value=>state.failures.push(value)}
  const bootstrap = {execute:(...args) => {
    state.calls.push(args)
    return state.result || {bootstrap:'ok',bootstrap_cleanup:'removed',probe_started:true,probe:{sdk:'ok',sdk_call:'ok',delivery:'ok',
      delivery_call:'ok',existing:'ok',existing_call:'ok',cleanup:'removed'}}
  }}
  const modules = name => name === 'fixture' ? bootstrap : require(name)
  return {ctx, env, state, github, core, modules}
}

test('trusted diagnostic runs without forwarding tokens and emits only classifications', async () => {
  const f = fixture()
  await execute(f.github,f.ctx,f.core,{env:f.env},f.modules)
  assert.deepEqual(f.state.failures, [])
  assert.equal(f.state.calls.length, 1)
  assert.equal(f.state.calls[0][1], 'original')
  assert.equal(f.state.calls[0][2], 'probe')
  assert.equal(f.state.calls[0][0].GH_TOKEN, undefined)
  assert.equal(f.state.calls[0][0].AXIOM_NPM_TOKEN, undefined)
  assert.match(f.state.logs[0], /^classification=\{/)
  assert.ok(!f.state.logs.join('').includes('C:\\'))
})

test('unauthorized context, moved refs and wrong runner never execute the probe', async () => {
  for (const mutate of [
    f => { f.ctx.eventName = 'pull_request' }, f => { f.ctx.ref = 'refs/heads/feature' },
    f => { f.ctx.payload.sender.id = 7 }, f => { f.env.GITHUB_REF_PROTECTED = 'false' },
    f => { f.env.GITHUB_RUN_ATTEMPT = '2' }, f => { f.ctx.payload.inputs.reviewed_sha = 'c'.repeat(40) },
    f => { f.state.main = 'd'.repeat(40) }, f => { f.state.target = 'e'.repeat(40) },
    f => { f.state.job.runner_id = 490 }, f => { f.state.fileHash = 'f'.repeat(40) }
  ]) {
    const f = fixture(); mutate(f)
    await execute(f.github,f.ctx,f.core,{env:f.env},f.modules)
    assert.equal(f.state.failures.length, 1)
    assert.equal(f.state.calls.length, 0)
  }
})

test('directory classification and cleanup tests run in the CI routing lane', () => {
  const result = require('node:child_process').spawnSync('python3',
    ['-m','unittest','tools.release.tests.test_ci01_handoff_probe'],
    {cwd:path.join(__dirname, '../..'), encoding:'utf8', timeout:30000})
  assert.equal(result.status, 0, 'directory probe unit tests failed')
})

test('lost probe output is reported as cleanup failed, not absent', async () => {
  const f=fixture()
  f.state.result={bootstrap:'probe_invalid',bootstrap_cleanup:'removed',probe_started:true}
  await execute(f.github,f.ctx,f.core,{env:f.env},f.modules)
  assert.equal(f.state.failures.length, 1)
  assert.equal(JSON.parse(f.state.logs[0].slice('classification='.length)).probe_cleanup, 'failed')
})
