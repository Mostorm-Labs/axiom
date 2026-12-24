// Run both embedded checks without a checkout, a network request or access to runner state.
const assert = require('node:assert/strict')
const {spawnSync} = require('node:child_process')
const fs = require('node:fs')
const path = require('node:path')
const test = require('node:test')
const root = path.resolve(__dirname, '../../../.github')
const yaml = name => fs.readFileSync(path.join(root,'workflows',name + '.yml'),'utf8')
const sdk = yaml('sdk-preview-release'), rn = yaml('rn-sdk-release')
const verifier = text => text.split('with: &mac-assignment\n')[1].split('          script: |\n')[1].split('\n      - ')[0]
const AsyncFunction = Object.getPrototypeOf(async function () {}).constructor
const run = new AsyncFunction('github','context','core','process','setTimeout',verifier(sdk))
const mac = {runner_id:490,runner_name:'mac-ci-arm64-02'}
const gin = {runner_id:666,runner_name:'mac-ci-arm64-03-Gin'}
// Build 232 Jobs API fields. Only assignment metadata is replayed, not the failed result.
const base = {head_sha:'4ad1c761594aa4ad81512c4049b4dfeea328829b',head_branch:'v2.9.0',
  runner_group_id:1, runner_group_name:'default', labels:['self-hosted','macOS','ARM64'],run_attempt:1}
const historical = [
  [51541154810,159290173934,'local g0'],[51541152462,159290171022,'local g1'],
  [51541091832,159290095386,'Build and verify web'],
  [51541091832,159290095200,'react-native / native (apple)']
].map(([run_id,id,name])=>({...base,run_id,id,name,...gin}))

async function verify(job, overrides={}, patch={}, response) {
  const env = {RUNNER_OS:'macOS', RUNNER_ARCH:'ARM64', RUNNER_ENVIRONMENT:'self-hosted',
    RUNNER_NAME:job.runner_name,GITHUB_REPOSITORY:'Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID:'1306396623',
    GITHUB_RUN_ATTEMPT:'1',GITHUB_REF_NAME:base.head_branch,MAC_JOB:job.name,MAC_SCOPE:'validation',...overrides}
  const exports = []
  const request = async (endpoint, args) => {
    assert.match(endpoint,/attempts\/\{attempt_number\}\/jobs$/)
    assert.equal(args.run_id,job.run_id)
    assert.equal(args.attempt_number,1)
    return {data:response || {total_count:1,jobs:[{...job,...patch}]}}
  }
  await run({request},{runId:job.run_id,sha:base.head_sha},
    {info:()=>{},exportVariable:(...args)=>exports.push(args)}, {env}, fn=>fn())
  assert.deepEqual(exports,[['AXIOM_RELEASE_MAC_ID', String(job.runner_id)]])
}

test('SDK and RN use the same pre-checkout proof for both members of Default',async()=>{
  assert.equal(verifier(sdk),verifier(rn))
  for (const job of historical.slice(0,2)) {
    await verify(job)
    await verify({...job,...mac})
  }
  for (const name of ['local apple','local protocol','local web','browser-probe']) {
    for (const host of [mac,gin]) await verify({...historical[0],name,...host})
  }
})
test('retained Web and RN artifacts require the LAN and publication owner',async()=>{
  for (const job of historical.slice(2)) {
    await assert.rejects(verify(job,{MAC_SCOPE:'delivery'}),/delivery requires Mac 490/)
    await verify({...job,...mac},{MAC_SCOPE:'delivery'})
  }
  assert.match(rn,/inputs.release_build_number && 'delivery' \|\| 'validation'/)
  assert.match(sdk,/MAC_JOB: Build and verify web\s+MAC_SCOPE: delivery/)
  for (const job of ['handoff','cleanup-delivery','publish','publish-web-preview','publish-npm',
                     'publish-rn-npm','publish-protocol','publish-mcp','notify-wecom','verify-release','protocol-candidate']) {
    const block = sdk.split('\n  '+job+':\n')[1].split(/\n  [a-z-]+:\n/)[0]
    assert.match(block,/\*delivery-mac|\*handoff-host|AXIOM_DELIVERY_MAC_LABEL/)
    assert.match(block.split('uses: actions\/checkout')[0],/\*verify-delivery-mac|MAC_SCOPE: delivery/)
  }
})
test('reject mismatches, partial evidence, different source, or ambiguous assignments',async()=>{
  for (const host of [mac,gin]) {
    const job = {...historical[1],...host}
    for (const patch of [{runner_id:host===mac?666:490},{runner_id:12},{runner_id:0},
      {runner_name:'unknown'},{runner_group_id:2},{runner_group_name:'other'},{labels:['self-hosted','macOS','X64']},
      {run_id:1},{run_attempt:2},{head_sha:'bad'},{head_branch:'other'},{name:'different role'}])
      await assert.rejects(verify(job,{},patch),/Unexpected|Missing/)
    for (const patch of [{RUNNER_ARCH:'X64'},{RUNNER_OS:'Windows'},{RUNNER_NAME:'mac-ci-arm64-03-gin'},
      {RUNNER_ENVIRONMENT:'github-hosted'},{GITHUB_REPOSITORY_ID:'1'},{MAC_SCOPE:''}])
      await assert.rejects(verify(job,patch),/Unexpected/)
    for (const jobs of [[job,job],[job]]) await assert.rejects(verify(job,{},{},{total_count:2,jobs}),/Ambiguous/)
  }
})
test('checkout and tools require a distinct release proof and never reuse main authorization',()=>{
  const env = {GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/tags/v2.9.0',
    GITHUB_REF:'refs/tags/v2.9.0',GITHUB_REPOSITORY:'Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID:'1306396623',
    RUNNER_ENVIRONMENT:'self-hosted',RUNNER_OS:'macOS',RUNNER_ARCH:'ARM64',GITHUB_JOB:'validation',
    GITHUB_ACTOR:'github-actions[bot]',GITHUB_TRIGGERING_ACTOR:'github-actions[bot]',
    GITHUB_EVENT_NAME:'workflow_dispatch',GITHUB_RUN_ATTEMPT:'1',DELIVER:'false'}
  function allowed(host,patch={}) {
    return spawnSync('/bin/bash',[path.join(root,'routing/mac-identity.sh')],{env:{...env,
      RUNNER_NAME:host.runner_name,AXIOM_RELEASE_MAC_ID:String(host.runner_id),...patch}}).status===0
  }
  for (const host of [mac,gin]) {
    assert.ok(allowed(host))
    assert.ok(allowed(host,{GITHUB_JOB:'native'}))
    for (const patch of [{AXIOM_RELEASE_MAC_ID:host===mac?'666':'490'},
      {AXIOM_MAIN_MAC_ID:String(host.runner_id),AXIOM_RELEASE_MAC_ID:''},
      {GITHUB_EVENT_NAME:'pull_request'},{GITHUB_TRIGGERING_ACTOR:'other'},{GITHUB_REF:'refs/heads/main'}])
      assert.equal(allowed(host,patch),false)
  }
  assert.equal(allowed(gin,{DELIVER:'true'}),false)
  assert.equal(allowed(gin,{GITHUB_JOB:'publish-npm'}),false)
})

test('unset delivery selector keeps Default, configured label scopes retained jobs only',()=>{
  // Exercise the actual runs-on expressions with the small subset of Actions functions used here.
  function selector(text, job) {
    const block = text.split('\n  '+job+':\n')[1].split('    timeout-minutes:')[0]
    const source = block.split('    runs-on: ')[1].split('${{ ')[1].split(' }}\n')[0]
    const evaluate = new Function('vars','inputs','matrix','needs','format','fromJSON','toJSON','return ('+source+')')
    return (label,inputs={},matrix={})=>evaluate({AXIOM_DELIVERY_MAC_LABEL:label},inputs,matrix,
      {identity:{outputs:{direct:'true'}}},(pattern,value)=>pattern.replaceAll('{{','{').replaceAll('}}','}').replace('{0}',()=>value),
      JSON.parse,JSON.stringify)
  }
  const labels = ['self-hosted','macOS','ARM64']
  const original = {group:'Default',labels}
  const native = selector(rn,'native')
  const build = selector(sdk,'build')
  const handoff = selector(sdk,'handoff')
  for (const label of ['', 'axiom-delivery-490', 'x","other']) {
    const expected = label ? {group:'Default',labels:[...labels,label]} : original
    assert.deepEqual(selector(sdk,'protocol-candidate')(label),expected)
    assert.deepEqual(build(label,{}, {platform:'web'}),expected)
    assert.deepEqual(handoff(label,{}, {role:'web'}),expected)
    assert.deepEqual(native(label,{release_build_number:'232'},{platform:'apple'}),expected)
    assert.deepEqual(native(label,{lane:'local'},{platform:'apple'}),original)
    assert.deepEqual(selector(rn,'validation')(label,{lane:'local'}),original)
    assert.equal(native(label,{lane:'hosted'},{platform:'apple'}),'macos-15')
    assert.equal(build(label,{}, {platform:'windows'}).group,'nearcast-tx-release-service')
    assert.equal(handoff(label,{}, {role:'winrn'}).group,'windows-build-signing')
  }
  assert.match(sdk.split('\n  cleanup-delivery:\n')[1],/runs-on: \*handoff-host/)
})
