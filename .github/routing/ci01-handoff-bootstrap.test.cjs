const test = require('node:test')
const assert = require('node:assert/strict')
const {execute, realOperations, DIGEST, URL} = require('../desktop/handoff-bootstrap.cjs')

function fixture() {
  const calls = [], state = {exists:false, fail:'', cleanup:true}
  const ops = {
    exists:() => state.exists,
    create:() => { calls.push('create'); if (state.fail === 'create') return false; state.exists=true; return state.fail !== 'create-partial' },
    mkdir:() => calls.push('mkdir'),
    download:() => { calls.push('download'); return state.fail !== 'download' },
    regular:() => true,
    safeDirectory:() => true,
    digest:() => state.fail === 'digest' ? 'bad' : DIGEST,
    extract:() => { calls.push('extract'); return state.fail !== 'extract' },
    version:() => { calls.push('version'); return state.fail !== 'version' },
    venv:() => { calls.push('venv'); return state.fail !== 'venv' },
    probe:() => { calls.push('probe'); return {status:0,stdout:'{"cleanup":"removed"}'} },
    remove:() => { calls.push('remove'); if (!state.cleanup) return false; state.exists=false; return true }
  }
  return {state,calls,ops,env:{SystemRoot:'/system',RUNNER_TEMP:'/temp',GITHUB_RUN_ID:'42'}}
}

test('fixed archive is verified before execution and cleanup is confirmed', () => {
  const f=fixture(), result=execute(f.env,'fixed source','fixed probe',f.ops)
  assert.equal(URL, 'https://api.nuget.org/v3-flatcontainer/python/3.12.10/python.3.12.10.nupkg')
  assert.equal(result.bootstrap, 'ok')
  assert.equal(result.bootstrap_cleanup, 'removed')
  assert.deepEqual(f.calls, ['create','mkdir','download','extract','version','venv','version','probe','remove'])
})

test('preexisting or untrusted artifacts never execute and are not deleted', () => {
  let f=fixture(); f.state.exists=true
  assert.deepEqual(execute(f.env,'source','probe',f.ops), {bootstrap:'preexisting',bootstrap_cleanup:'not_created',probe_started:false})
  assert.deepEqual(f.calls, [])
  f=fixture(); f.state.fail='digest'
  assert.deepEqual(execute(f.env,'source','probe',f.ops), {bootstrap:'digest_mismatch',bootstrap_cleanup:'removed',probe_started:false})
  assert.ok(!f.calls.includes('extract') && !f.calls.includes('probe'))
  f=fixture(); f.state.fail='download'
  assert.deepEqual(execute(f.env,'source','probe',f.ops), {bootstrap:'download_failed',bootstrap_cleanup:'removed',probe_started:false})
  assert.ok(!f.calls.includes('extract'))
})

test('failure to create or clean up is not reported as a clean run', () => {
  let f=fixture(); f.state.fail='create'
  assert.deepEqual(execute(f.env,'source','probe',f.ops), {bootstrap:'directory_failed',bootstrap_cleanup:'not_created',probe_started:false})
  f=fixture(); f.state.fail='create-partial'
  assert.deepEqual(execute(f.env,'source','probe',f.ops), {bootstrap:'directory_failed',bootstrap_cleanup:'failed',probe_started:false})
  assert.ok(!f.calls.includes('remove'))
  f=fixture(); f.state.fail='extract'; f.state.cleanup=false
  assert.deepEqual(execute(f.env,'source','probe',f.ops), {bootstrap:'extract_failed',bootstrap_cleanup:'failed',probe_started:false})
  f=fixture(); f.state.fail='version'
  assert.deepEqual(execute(f.env,'source','probe',f.ops), {bootstrap:'python_version',bootstrap_cleanup:'removed',probe_started:false})
  assert.ok(!f.calls.includes('venv'))
  f=fixture(); f.state.fail='venv'
  assert.deepEqual(execute(f.env,'source','probe',f.ops), {bootstrap:'venv_failed',bootstrap_cleanup:'removed',probe_started:false})
  assert.ok(!f.calls.includes('probe'))
})

test('every child receives only its fixed environment and the download is TLS-only', () => {
  const cp = require('node:child_process'), saved = cp.spawnSync, calls = []
  cp.spawnSync = (exe,args,options) => { calls.push({exe,args,options}); return {status:0,stdout:'{}'} }
  try {
    const ops = realOperations({SystemRoot:'/system',TEMP:'/temp',TMP:'/temp',RUNNER_TEMP:'/runner',
      GH_TOKEN:'secret', AXIOM_NPM_TOKEN:'secret'}, 'original', 'probe')
    ops.create('/runner/root','/temp')
    ops.download('/runner/archive','/temp')
    ops.version('/runner/python','/temp')
    ops.probe('/runner/python','/runner/root','42','/temp')
    ops.remove('/runner/root','/temp')
    for (const call of calls) {
      assert.equal(call.options.env.GH_TOKEN, undefined)
      assert.equal(call.options.env.AXIOM_NPM_TOKEN, undefined)
      assert.equal(call.options.env.PATH, undefined)
    }
    const download = calls.find(call => call.args.includes(URL))
    assert.ok(download.args.includes('--proto') && download.args.includes('--proto-redir'))
    assert.equal(download.args[download.args.indexOf('--proto')+1], '=https')
    assert.equal(download.args[download.args.indexOf('--proto-redir')+1], '=https')
  } finally { cp.spawnSync = saved }
})

test('a lost probe result never claims it was not started', () => {
  const f=fixture()
  f.ops.probe=() => ({status:1,stdout:'invalid'})
  const result=execute(f.env,'source','probe',f.ops)
  assert.equal(result.bootstrap, 'probe_invalid')
  assert.equal(result.probe_started, true)
  assert.equal(result.bootstrap_cleanup, 'removed')
})
