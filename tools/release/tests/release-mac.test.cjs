// Run both embedded checks without a checkout, a network request or access to runner state.
const assert = require('node:assert/strict')
const {spawnSync} = require('node:child_process')
const fs = require('node:fs')
const path = require('node:path')
const test = require('node:test')
const root = path.resolve(__dirname, '../../../.github')
const yaml = name => fs.readFileSync(path.join(root,'workflows',name + '.yml'),'utf8')
const sdk = yaml('sdk-execute'), rn = yaml('rn-execute')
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
  const env = {GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@refs/tags/v2.9.0',RUNNER_OS:'macOS', RUNNER_ARCH:'ARM64', RUNNER_ENVIRONMENT:'self-hosted',
    RUNNER_NAME:job.runner_name,GITHUB_REPOSITORY:'Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID:'1306396623',
    GITHUB_RUN_ATTEMPT:'1',GITHUB_REF_NAME:base.head_branch,MAC_JOB:job.name,MAC_SCOPE:'pool',...overrides}
  const exports = []
  const request = async (endpoint, args) => {
    assert.match(endpoint,/attempts\/\{attempt_number\}\/jobs$/)
    assert.equal(args.run_id,job.run_id)
    assert.equal(args.attempt_number,1)
    const prefix=env.GITHUB_WORKFLOW_REF.includes('rn-sdk-release.yml')?'rn / ':'sdk / '
    return {data:response || {total_count:1,jobs:[{...job,name:prefix+job.name,...patch}]}}
  }
  const rest={repos:{getCommit:async()=>({data:{sha:env.DRIFT?'other':base.head_sha}})}}
  await run({request,rest},{runId:job.run_id,sha:base.head_sha,ref:'refs/tags/v2.9.0'},
    {info:()=>{},exportVariable:(...args)=>exports.push(args)}, {env}, fn=>fn())
  assert.deepEqual(exports,env.MAC_SCOPE==='hosted' ? [['AXIOM_RELEASE_MAC_ID','hosted']] :
    [['AXIOM_MAC_SCOPE',env.MAC_SCOPE],['AXIOM_RELEASE_MAC_ID', String(job.runner_id)]])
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
test('publication follows one approved owner and rejects cross-host reuse or reruns',async()=>{
  for(const [host,label] of [[mac,'axiom-delivery-490'],[gin,'axiom-check-666']]) {
    const job={...historical[2],...host,labels:[...base.labels,label]}
    const env={MAC_SCOPE:String(host.runner_id)}
    await verify(job,env)
    await assert.rejects(verify(job,env,{labels:base.labels}))
    await assert.rejects(verify(job,{MAC_SCOPE:host===mac?'666':'490'}))
    await assert.rejects(verify(job,{...env,GITHUB_RUN_ATTEMPT:'2'}))
    await assert.rejects(verify(job,{MAC_SCOPE:'hosted'}))
  }
  await verify(historical[2],{MAC_SCOPE:'hosted',RUNNER_ENVIRONMENT:'github-hosted'})
  for(const name of ['publish','publish-web-preview','publish-npm','publish-rn-npm','publish-protocol','publish-mcp','notify-wecom']) {
    const block=sdk.split('\n  '+name+':\n')[1].split(/\n  [a-z-]+:\n/)[0]
    if (name==='publish-web-preview') assert.match(block,/environment: axiom-release\n/)
    else if (name==='publish-npm') {
      assert.match(block,/environment: .*github.event_name == 'push' && 'axiom-transfer-2105'/)
      assert.match(block,/runs-on: .*github.event_name == 'push' && 'ubuntu-24.04'/)
      assert.match(block,/needs.publish.outputs.web_proof/)
      assert.doesNotMatch(block,/AXIOM_SEALED_IDENTITY|AXIOM_XFER_/)
    }
    else assert.match(block,/environment: .*github.event_name == 'push' && 'axiom-release-2105' \|\| 'axiom-release'/)
    assert.match(block,/fromJSON\(needs.mac-owner.outputs.selector\)/)
    assert.match(block.split('uses: actions\/checkout')[0],/\*verify-delivery-mac|MAC_SCOPE:/)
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
    for (const jobs of [[job,job],[job]]) await assert.rejects(verify(job,{},{},{total_count:2,jobs:jobs.map(j=>({...j,name:'sdk / '+j.name}))}),/Ambiguous/)
  }
})
test('checkout and tools require a distinct release proof and never reuse main authorization',()=>{
  const env = {GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/tags/v2.9.0',
    GITHUB_REF:'refs/tags/v2.9.0',GITHUB_REPOSITORY:'Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID:'1306396623',
    RUNNER_ENVIRONMENT:'self-hosted',RUNNER_OS:'macOS',RUNNER_ARCH:'ARM64',GITHUB_JOB:'validation',
    GITHUB_ACTOR:'github-actions[bot]',GITHUB_TRIGGERING_ACTOR:'github-actions[bot]',
    GITHUB_EVENT_NAME:'workflow_dispatch',GITHUB_RUN_ATTEMPT:'1',DELIVER:'false',AXIOM_MAC_SCOPE:'pool'}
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

test('SDK and RN resolve the frozen selector for Windows, Apple and delivery',()=>{
  function select(text, name, selector, matrix, inputs={}) {
    const block=text.split('\n  '+name+':\n')[1].split('    timeout-minutes:')[0]
    const source=block.split('    runs-on: ')[1].split('${{ ')[1].split(' }}\n')[0]
      .replaceAll('needs.mac-owner','needs.owner')
    const run=new Function('inputs','matrix','needs','fromJSON','github','return ('+source+')')
    return run(inputs,matrix,{identity:{outputs:{direct:'true',recipient:inputs.recipient}},owner:{outputs:{selector,owner:typeof JSON.parse(selector)==='string'?'hosted':'490'}}},JSON.parse,{event_name:inputs.recipient?'push':'workflow_dispatch'})
  }
  for (const target of ['macos-15',...['axiom-delivery-490','axiom-check-666'].map(label=>
    ({group:'Default',labels:['self-hosted','macOS','ARM64',label]}))]) {
    const selector=JSON.stringify(target)
    assert.deepEqual(select(sdk,'build',selector,{platform:'web'}),target)
    assert.deepEqual(select(sdk,'handoff',selector,{role:'web'}),target)
    const owner=typeof target==='string'?'hosted':target.labels.at(-1).split('-').at(-1)
    assert.deepEqual(select(rn,'native',selector,{platform:'apple'},{owner}),target)
    const windows=select(sdk,'build-windows',selector,{platform:'windows'})
    const winrn=select(rn,'native',selector,{platform:'winrn'},{owner})
    if (owner==='hosted') {
      const sealed = {owner,recipient:'age-public'}
      assert.equal(select(sdk,'build-windows',selector,{platform:'windows'},sealed),'windows-2025')
      assert.equal(select(rn,'native',selector,{platform:'winrn'},sealed),'windows-2025')
      assert.equal(select(sdk,'build',selector,{platform:'web'},sealed),'macos-15')
      assert.equal(select(rn,'native',selector,{platform:'apple'},sealed),'macos-15')
      assert.equal(windows,'windows-2025')
      assert.equal(winrn,'windows-2025')
      assert.equal(select(sdk,'handoff',selector,{role:'winrn'}),'macos-15')
      continue
    }
    assert.equal(windows.group,'nearcast-tx-release-service')
    assert.equal(winrn.group,'windows-build-signing')
    assert.equal(select(sdk,'handoff',selector,{role:'winrn'}).group,'windows-build-signing')
  }
  assert.match(sdk.split('\n  cleanup-delivery:\n')[1],/runs-on: \*handoff-host/)
})

test('standalone RN, nested Apple and cleanup require exact assignment even on drift',async()=>{
  await verify(historical[0],{GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/tags/v2.9.0'})
  await verify(historical[3])
  await assert.rejects(verify(historical[2],{DRIFT:true}),/Release tag changed/)
  const cleanup={...historical[2],name:'cleanup-delivery (web)'}
  await verify(cleanup,{DRIFT:true})
  await assert.rejects(verify(cleanup,{DRIFT:true},{runner_id:490}),/Unexpected/)
})

test('hosted release routes never request a local regression child or remote cleanup',async()=>{
  const route = require('../../../.github/routing/main-route.cjs')
  for (const platform of ['mac','win']) {
    const github = {rest:{actions:{}}, request:()=>assert.fail('local dispatch')}
    assert.equal(await route({platform,github,context:{},policy:'hosted'}),'hosted')
  }
  const main=yaml('main-regression')
  assert.match(main,/MAC_POLICY: .*inputs.hosted && 'hosted'/)
  assert.match(main,/RELEASE_HOSTED: .*inputs.hosted/)
  for (const text of [sdk,rn]) {
    assert.match(text,/github-hosted\/Windows\/X64/)
    assert.match(text,/install_msvc_14_51.ps1[\s\S]*windows-tools.ps1/)
    assert.match(text,/WINDOWS_SIGNER_SHA256:[\s\S]*local_delivery upload[\s\S]*if: always\(\) && env.PORTABLE == 'true'/)
    assert.match(text,/prefix \+ context.runId/)
  }
  assert.equal(sdk.split(/role: .*owner == 'hosted' && '\["web"\]'/).length-1,2)
  assert.match(sdk,/share.ps1" -Preflight[\s\S]*dispatch.ps1" -Preflight[\s\S]*verify.cmd[\s\S]*steps.share.outputs.dll/)
  for(const name of ['share','dispatch','receive'])
    assert.match(fs.readFileSync(path.join(root,'desktop',name+'.ps1'),'utf8'),/require-runner\.ps1/)
})

test('only hardware consumption is bound to 463, for both phases and the same SHA',async()=>{
  const desktop=sdk.split('\n  desktop-ready:\n')[1].split(/\n  \S/)[0]
  const guard=desktop.split('id: assignment\n')[1].split('          script: |\n')[1].split('\n      - ')[0]
  const verify=new AsyncFunction('github','context','process','setTimeout',guard)
  for (const phase of ['ready','accept']) {
    const env={RUNNER_NAME:'windows-ci-02',RUNNER_OS:'Windows',RUNNER_ENVIRONMENT:'self-hosted',
      RUNNER_ARCH:'X64',PHASE:phase,GITHUB_JOB:'desktop-'+phase,RELEASE_RECIPIENT:'age1'+'a'.repeat(58)}
    const context={eventName:'push',ref:'refs/tags/v2.10.5',runId:42,sha:'a'.repeat(40)}
    const job={id:123,name:'sdk / desktop-'+phase,runner_name:env.RUNNER_NAME,
      runner_group_name:'nearcast-tx-release-service',runner_id:463,run_id:42,
      run_attempt:1,head_sha:context.sha,status:'in_progress',labels:['self-hosted','Windows','X64','build',env.RUNNER_NAME]}
    const run=(changes={},extra={},sha=context.sha,frames=[])=>{
      const actions={listJobsForWorkflowRunAttempt:async({run_id,attempt_number})=>{
        assert.equal(run_id,42)
        assert.equal(attempt_number,1)
        return {data:frames.shift() || {total_count:1,jobs:[{...job,...changes}]}}
      }}
      return verify({rest:{actions,repos:{getCommit:async()=>({data:{sha}})}}},context,
        {env:{...env,...extra}},resolve=>resolve())
    }
    await run()
    await run({}, {}, context.sha,[{total_count:0,jobs:[]},{total_count:2,jobs:[job]},
      {total_count:1,jobs:[{...job,runner_id:0,status:'queued'}]}])
    for (const frame of [{total_count:2,jobs:[job,job]}, {total_count:1,jobs:[{...job,status:'completed'}]},
      {total_count:2,jobs:[{...job,id:124}]}, {total_count:2,jobs:[{...job,runner_id:464}]}])
      await assert.rejects(run({}, {}, context.sha,[frame]))
    for (const changed of [{runner_id:464},{runner_name:'other'},{runner_group_name:'Default'}, {name:'wrong'},
      {run_id:4},{run_attempt:2},{head_sha:'foreign'},{status:'queued'},{labels:[]}])
      await assert.rejects(run(changed))
    await assert.rejects(run({},{RUNNER_ENVIRONMENT:'github-hosted'}))
    await assert.rejects(run({},{GITHUB_JOB:'build-windows'}))
    await assert.rejects(run({}, {}, 'different'))
  }
  assert.doesNotMatch(desktop,/verify\.cmd|build_native_sdk|npm publish|upload-artifact/)
  assert.match(desktop,/share.ps1 -Preflight[\s\S]*dispatch.ps1 -Preflight[\s\S]*desktop_packet[\s\S]*HOSTED_DLL[\s\S]*dispatch.ps1 -CleanupOnly/)
})

test('only the tag verifier and publishers may unwrap packets, uploads are exact and expire',()=>{
  for (const text of [rn,yaml('rn-sdk-release')]) assert.doesNotMatch(text,/AXIOM_HANDOFF_KEY|AXIOM_XFER_|AXIOM_SEALED_IDENTITY/)
  const wrapper=yaml('sdk-preview-release')
  assert.equal((wrapper.match(/AXIOM_XFER_/g)||[]).length,2)
  assert.doesNotMatch(wrapper,/AXIOM_HANDOFF_KEY|AXIOM_SEALED_IDENTITY|secrets\s*\[|secrets:\s*inherit/)
  const jobBody = name => sdk.split('\n  '+name+':\n')[1].split(/\n  \S/)[0]
  const credentials = jobBody('credentials')
  assert.match(credentials,/environment: .*github.event_name == 'push' && 'axiom-release-2105'/)
  assert.doesNotMatch(credentials,/AXIOM_SEALED_IDENTITY/)
  for (const name of ['publish','publish-protocol']) {
    assert.match(jobBody(name),/ - \*protocol-proof/)
    assert.match(jobBody(name),/AXIOM_EXPECTED_RECIPIENT: .*needs.identity.outputs.recipient/)
  }
  assert.match(jobBody('publish-mcp'),/ - \*npm-restore/)
  for (const name of ['verify-release','publish','publish-rn-npm','publish-web-first']) {
    assert.match(jobBody(name),/AXIOM_EXPECTED_RECIPIENT: .+outputs.recipient/)
    assert.match(jobBody(name),/AXIOM_SEALED_IDENTITY: .*secrets\.AXIOM_XFER_2105_/)
  }
  assert.match(rn,/environment: .*github.event_name == 'push' && 'axiom-transfer-2105'/)
  for (const job of ['protocol-candidate','build','build-windows','react-native','handoff','cleanup-delivery']) {
    const block=jobBody(job)
    if (['protocol-candidate','build'].includes(job)) assert.match(block,/environment: .*'axiom-transfer-2105'/)
    assert.doesNotMatch(block,/AXIOM_HANDOFF_KEY|AXIOM_XFER_|AXIOM_SEALED_IDENTITY|AXIOM_NPM_TOKEN/)
  }
  assert.match(sdk,/verify-release:\n    environment: .*'axiom-verify-2105'/)
  assert.match(sdk,/if: github.event_name == 'push'[\s\S]*registry_receipt.py --verify-push/)
  assert.match(sdk,/Verified protocol packet [\s\S]*exchange restore protocol-artifact/)
  assert.match(sdk,/gh release upload .+\.zip release-assets\/SHA256SUMS release-assets\/release.json\n +python3 -m tools.release.local_delivery verify-draft/)
  for(const text of [sdk,rn]) {
    for (const upload of text.split('uses: actions/upload-artifact@').slice(1)) {
      const step=upload.split('\n      - ')[0]
      assert.match(step,/^[a-f0-9]{40}\n/)
      assert.match(step,/path: .*sealed\.age\n +retention-days: 1[\s\S]*if-no-files-found: error\n +overwrite: false/)
    }
    assert.match(text,/always\(\).*runner.environment == 'github-hosted'[\s\S]*'sealed-'/)
  }
})

test('the protected tag writes Web first and only advances from verified results',()=>{
  const job = name => sdk.split('\n  '+name+':\n')[1].split(/\n  \S/)[0]
  const run = (name, overrides={}, event={}) => {
    const source = job(name).split('    if: >-\n')[1].split(/\n    \S/)[0]
      .replace(/needs\.([\w-]+)/g,"needs['$1']")
    const success = {result:'success',outputs:{recipient:'release',owner:'hosted',proof:'proof',packet:'packet',accepted:'packet'}}
    const needs = new Proxy({'desktop-ready':{result:'success',outputs:{recipient:'hardware'}},
      'protocol-check':{result:'skipped'},'desktop-preflight':{result:'skipped'},...overrides},
      {get:(jobs,key)=>jobs[key] || success})
    return new Function('github','needs','inputs','cancelled','startsWith','return ('+source+')')(
      {event_name:'push',ref:'refs/tags/v2.10.5',ref_protected:true,...event},needs,{},()=>false,(s,p)=>s.startsWith(p))
  }
  for (const scope of ['true','false','']) {
    const selected=run('publish-rn-npm',{'verify-release':{result:'success',outputs:{include_rn:scope}}})
    assert.equal(selected,scope==='true')
  }
  assert.match(job('react-native'),/include_rn: .*needs.identity.outputs.include_rn == 'true'/)
  assert.match(rn,/inputs.release_build_number && !inputs.include_rn.*\["apple"\]/)
  assert.match(job('publish-rn-npm'),/tools.release.rn_publish[\s\S]*if: github.event_name == 'workflow_dispatch'[\s\S]*npm publish/)
  const first=job('publish-web-first')
  assert.match(first,/runs-on: macos-15[\s\S]*environment: axiom-release-2105/)
  assert.doesNotMatch(first,/: write|gh release|npm publish/)
  assert.match(first,/\*protocol-proof[\s\S]*web_first restore[\s\S]*vars.AXIOM_DESKTOP_RECIPIENT[\s\S]*web_first publish/)
  assert.ok(run('publish-web-first'))
  for(const key of ['identity','regression-proof','desktop-ready','build','release-conformance','release-semantic','protocol-candidate']) {
    for(const result of ['skipped','cancelled','failure']) {
      assert.ok(!run('publish-web-first',{[key]:{result,outputs:{}}}))
    }
  }
  for(const event of [{ref_protected:false},{ref:'refs/tags/v2.10.2'},{event_name:'workflow_dispatch'}])
    assert.ok(!run('publish-web-first',{},event))
  assert.ok(!run('publish-web-first',{'desktop-ready':{result:'success',outputs:{recipient:'release'}}}))
  for(const name of ['build-windows','react-native','publish']) {
    assert.ok(run(name))
    for(const predecessor of [{result:'failure'},{result:'success',outputs:{proof:''}}])
      assert.ok(!run(name,{'publish-web-first':predecessor}))
  }
  assert.ok(run('handoff'))
  for(const state of [{result:'failure'},{result:'skipped'},{result:'success',outputs:{accepted:'other'}}])
    assert.ok(!run('handoff',{'desktop-accept':state}))
  assert.match(job('publish'),/WEB_PROOF: .*needs\.publish-web-first\.outputs\.proof[\s\S]*web_first verify[\s\S]*gh release create/)
  assert.match(job('publish-npm'),/if: github\.event_name == 'workflow_dispatch'[\s\S]*npm publish/)
  assert.match(job('identity'),/refs\/tags\/v2\.10\.5.*test "\$GITHUB_EVENT_NAME" = push/)
})

test('the hardware public key must be independently pinned before the Web write',()=>{
  const check=sdk.split('ACTUAL: ${{ needs.desktop-ready.outputs.recipient }}\n')[1].split('run: |\n')[1].split('\n')[0]
  const key='age1'+'d'.repeat(58), release='age1'+'r'.repeat(58)
  const verify=(pin,value)=>spawnSync('bash',['-c',check],{env:{EXPECTED:pin,ACTUAL:value,AXIOM_EXPECTED_RECIPIENT:release}}).status
  assert.equal(verify(key,key),0)
  for(const [pin,value] of [['',key],['',''],[key,release],[release,release],[key,key.toUpperCase()]])
    assert.notEqual(verify(pin,value),0)
})

test('protected SDK push selects one hosted lane and runs RELEASE checks in that attempt',async()=>{
  const route=yaml('sdk-route')
  const direct=route.split('\n  hosted:\n')[1].split('\n  controller:\n')[0]
  const legacy=route.split('\n  controller:\n')[1]
  assert.match(legacy,/github.event_name == 'workflow_dispatch'/)
  assert.match(direct,/if: github.event_name == 'push'/)
  assert.doesNotMatch(direct,/: write|secrets\.|sdk_route\.py|dispatches|self-hosted|continue-on-error/)
  const bind=new AsyncFunction('github','context','core','process',
    direct.split('          script: |\n')[1].split('\n      - ')[0])
  const repo={owner:'Mostorm-Labs',repo:'axiom'},sha='a'.repeat(40),ref='refs/tags/v2.10.5'
  const runId=190,actor='luckievan',eventName='push',repository={id:1306396623}
  const path='.github/workflows/sdk-preview-release.yml'
  const base={id:runId,path,run_attempt:1,run_number:42,head_sha:sha,head_branch:'v2.10.5',event:eventName,
    repository,head_repository:repository,actor:{login:actor},triggering_actor:{login:actor},status:'in_progress'}
  const proof=[runId,1,sha,ref].join(':')
  const simulate=async(role,overrides={},run={},drift='')=>{
    const env={ROLE:role,PROTECTED:'true',FORMAL:'true',POLICY:'hosted',CADENCE:'RELEASE',
      GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/'+path+'@'+ref,GITHUB_RUN_ATTEMPT:'1',PROOF:proof,
      CONTROL_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-route.yml@refs/heads/main',CONTROL_SHA:sha,
      RUNNER_ENVIRONMENT:'github-hosted',RUNNER_OS:role==='owner'?'Linux':'macOS',
      RUNNER_ARCH:'ARM64',AXIOM_BUILD_NUMBER:'42',...overrides}
    const actions={getWorkflowRun:async({run_id})=>{assert.equal(run_id,runId);return {data:{...base,...run}}}}
    const repos={getCommit:async({ref})=>({data:{sha:ref===drift?'changed':sha}})}
    const out={}
    await bind({rest:{actions,repos}},{repo,sha,ref,actor,eventName,runId},
      {setOutput:(name,value)=>{out[name]=value}},{env})
    return out
  }
  const job=name=>sdk.split('\n  '+name+':\n')[1].split(/\n  \S/)[0]
  assert.match(job('regression-proof'),/evidence: .*needs.full-regression.outputs.evidence/)
  // Replay each real workflow_call argument with the prior job outputs.
  const needs={identity:{outputs:{target:'hosted',fallback:'false',build_number:'42'}},
    'regression-proof':{outputs:{evidence:proof}}}
  const evaluate=raw=>{
    const expression=raw.match(/^\$\{\{ (.+) \}\}$/)
    if (!expression) return raw
    const source=expression[1].replace(/needs\.([\w-]+)/g,"needs['$1']")
    return new Function('github','needs','inputs','vars','return '+source)(
      {event_name:'push'},needs,{web_preview:'off'},{AXIOM_MAC_POLICY:'02'})
  }
  for (const [name,role] of [['mac-owner','owner'],['release-conformance','g0'],['release-semantic','g1']]) {
    const call=job(name)
    assert.match(call,/needs: .*regression-proof/)
    const args=Object.fromEntries(call.split('    with:\n')[1].trimEnd().split('\n').map(line=>{
      const [,key,value]=line.match(/^      (\w+): (.+)$/)
      return [key,evaluate(value)]
    }))
    assert.deepEqual(args,{role,evidence:proof,policy:'hosted',build:'42',formal:true,cadence:'RELEASE',
      ...(role==='owner'?{}:{preview:false})})
    const runner=direct.match(/runs-on: \$\{\{ (.+) \}\}/)[1]
    assert.equal(new Function('inputs','return '+runner)({role}),role==='owner'?'ubuntu-24.04':'macos-15')
    needs[name]={outputs:await simulate(role)}
    assert.deepEqual(needs[name].outputs,role==='owner'?{owner:'hosted',policy:'hosted',selector:'"macos-15"'}:{})
    for (const bad of [{PROTECTED:'false'},{FORMAL:'false'},{POLICY:'02'},{ROLE:'web'},{CADENCE:'NIGHTLY'},
      {CONTROL_SHA:'other'},{CONTROL_REF:ref},{GITHUB_RUN_ATTEMPT:'2'},{GITHUB_WORKFLOW_REF:'foreign'},
      {RUNNER_ENVIRONMENT:'self-hosted'},{RUNNER_OS:'Windows'},{PROOF:''},{PROOF:proof.replace(':1:',':2:')},
      {PROOF:proof.replace('190','191')},{PROOF:proof.replace(ref,'other')},{PROOF:proof.replace(sha,'other')}])
      await assert.rejects(simulate(role,bad))
    for (const bad of [{id:2},{run_attempt:2},{run_number:43},{head_sha:'other'},{head_branch:'main'},
      {event:'workflow_dispatch'},{path:'other'},{actor:{}},{triggering_actor:{}},{status:'completed'},
      {repository:{}},{head_repository:{}}]) await assert.rejects(simulate(role,{},bad))
    for (const stale of [ref,'refs/heads/main']) await assert.rejects(simulate(role,{},{},stale))
  }
  await assert.rejects(simulate('g1',{RUNNER_ARCH:'X64'}))
  for (const [role,script] of [['g0','release-conformance.sh'],['g1','semantic-check.sh']])
    assert.ok(direct.split('      - ').some(step=>step.includes("inputs.role == '"+role+"'") &&
      step.includes('run: bash .github/routing/'+script)))
  assert.match(direct,/stage_locked_assets.py --semantic-only macos-arm64[\s\S]*--core --semantic --target macos-arm64/)
})
