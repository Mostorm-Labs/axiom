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
const base = {id:100,status:'in_progress',head_sha:'4ad1c761594aa4ad81512c4049b4dfeea328829b',head_branch:'v2.9.0',
  runner_group_id:1, runner_group_name:'default', labels:['self-hosted','macOS','ARM64'],run_attempt:1}
const historical = [
  [51541154810,159290173934,'local g0'],[51541152462,159290171022,'local g1'],
  [51541091832,159290095386,'Build and verify web'],
  [51541091832,159290095200,'native-sdk / native (apple)']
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
  // The protected Linux guard and native revision guard precede the shared assignment proof.
  assert.equal(verifier(sdk).replace(/            if \(context.eventName === 'push' \|\| RUNNER_OS === 'Linux'\) \{[\s\S]*?\n            \}\n/,''),verifier(rn).replace(/            if \(context.eventName === 'push' \|\| MAC_JOB === 'native-sdk \/ native \(apple\)' \|\| RUNNER_ENVIRONMENT === 'self-hosted' \|\| MAC_SCOPE !== 'hosted'\) \{[\s\S]*?\n            \}\n/,''))
  for (const job of historical.slice(0,2)) {
    await verify(job)
    await verify({...job,...mac})
  }
  for (const name of ['local apple','local protocol','local web','browser-probe']) {
    for (const host of [mac,gin]) await verify({...historical[0],name,...host})
  }
})
test('publication follows one approved owner and rejects cross-host reuse or reruns',async()=>{
  for(const [host,label] of [[mac,'axiom-delivery-490'],[gin,'mac-ci-arm64-03']]) {
    const job={...historical[2],...host,labels:[...base.labels,label]}
    const env={MAC_SCOPE:String(host.runner_id)}
    await verify(job,env)
    await assert.rejects(verify(job,env,{labels:base.labels}))
    await assert.rejects(verify(job,{MAC_SCOPE:host===mac?'666':'490'}))
    await assert.rejects(verify(job,{...env,GITHUB_RUN_ATTEMPT:'2'}))
    await assert.rejects(verify(job,{MAC_SCOPE:'hosted'}))
  }
  await verify(historical[2],{MAC_SCOPE:'hosted',RUNNER_ENVIRONMENT:'github-hosted'})
  for(const name of ['publish','publish-web-preview','publish-npm','publish-protocol','publish-mcp','notify-wecom']) {
    const block=sdk.split('\n  '+name+':\n')[1].split(/\n  [a-z-]+:\n/)[0]
    if (name==='publish-web-preview') assert.match(block,/environment: axiom-release\n/)
    else if (name==='publish-npm') {
      assert.match(block,/environment: .*github.event_name == 'push' && 'axiom-transfer-2122'/)
      assert.match(block,/runs-on: .*github.event_name == 'push' && 'ubuntu-24.04'/)
      assert.match(block,/needs.publish.outputs.web_proof/)
      assert.doesNotMatch(block,/AXIOM_SEALED_IDENTITY|AXIOM_XFER_/)
    }
    else assert.match(block,/environment: .*github.event_name == 'push' && 'axiom-release-2122' \|\| 'axiom-release'/)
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
  const sha = 'a'.repeat(40)
  const env = {GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/tags/v2.9.0',
    GITHUB_REF:'refs/tags/v2.9.0',GITHUB_REF_PROTECTED:'true',GITHUB_SHA:sha,CONTROL_SHA:sha,
    GITHUB_REPOSITORY:'Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID:'1306396623',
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
    assert.ok(allowed(host,{GITHUB_REF:'refs/heads/main',GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/heads/main'}))
    assert.ok(allowed(host,{GITHUB_REF:'refs/heads/main',GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/heads/main',GITHUB_REF_PROTECTED:'false'}))
    for (const patch of [{AXIOM_RELEASE_MAC_ID:host===mac?'666':'490'},
      {AXIOM_MAIN_MAC_ID:String(host.runner_id),AXIOM_RELEASE_MAC_ID:''},
      {GITHUB_EVENT_NAME:'pull_request'},{GITHUB_TRIGGERING_ACTOR:'other'},{GITHUB_REF:'refs/heads/main'},
      {GITHUB_REF:'refs/heads/feature',GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/heads/feature'},
      {GITHUB_REF_PROTECTED:'false'},{CONTROL_SHA:'b'.repeat(40)},
      {GITHUB_REF:'refs/heads/main',GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/heads/main',GITHUB_REF_PROTECTED:'false',CONTROL_SHA:'b'.repeat(40)},
      {GITHUB_REF:'refs/heads/main',GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@refs/heads/main',GITHUB_JOB:'native',DELIVER:'true',PORTABLE:'true',GITHUB_ACTOR:'luckievan',GITHUB_TRIGGERING_ACTOR:'luckievan',AXIOM_MANUAL_REVIEW:sha,GITHUB_REF_PROTECTED:'false'}])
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
  for (const target of ['macos-15',...['axiom-delivery-490','mac-ci-arm64-03'].map(label=>
    ({group:'Default',labels:['self-hosted','macOS','ARM64',label]}))]) {
    const selector=JSON.stringify(target)
    assert.deepEqual(select(sdk,'build',selector,{platform:'web'}),target)
    const owner=typeof target==='string'?'hosted':(target.labels.at(-1)==='mac-ci-arm64-03'?'666':'490')
    assert.deepEqual(select(rn,'native',selector,{platform:'apple'},{owner}),target)
    if (owner==='hosted') {
      const sealed = {owner,recipient:'age-public'}
      assert.equal(select(sdk,'build',selector,{platform:'web'},sealed),'macos-15')
      assert.equal(select(rn,'native',selector,{platform:'apple'},sealed),'macos-15')
      for (const [mode,extra] of [['pool',[]],['02',['axiom-delivery-490']],['03',['mac-ci-arm64-03']]])
        assert.deepEqual(select(rn,'native',selector,{platform:'apple'},{...sealed,target:mode}),
          {group:'Default',labels:[...base.labels,...extra]})
      continue
    }
  }
})

test('standalone RN, nested Apple and cleanup require exact assignment even on drift',async()=>{
  await verify(historical[0],{GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@refs/tags/v2.9.0'})
  await verify(historical[3])
  await assert.rejects(verify(historical[2],{DRIFT:true}),/Release tag changed/)
  const cleanup={...historical[2],name:'cleanup-delivery (web)'}
  await assert.rejects(verify(cleanup,{DRIFT:true}),/Release tag changed/)
  await assert.rejects(verify(cleanup,{},{runner_id:490}),/Unexpected/)
})

test('hosted release routes never request a local regression child or remote cleanup',async()=>{
  const route = require('../../../.github/routing/main-route.cjs')
  for (const platform of ['mac','win']) {
    const github = {rest:{actions:{}}, request:()=>assert.fail('local dispatch')}
    assert.equal(await route({platform,github,context:{},policy:'hosted'}),'hosted')
  }
  const main=yaml('main-regression')
  assert.match(main,/MAC_POLICY: .*inputs.hosted && 'hosted'/)
  assert.doesNotMatch(main, /route_win|main-local-win|platform:'win'/)
  assert.match(main, /windows:\n    if: \$\{\{ !inputs.hosted \}\}\n    needs: admit\n    uses: .*ci-sdk.yml[\s\S]*platforms: '\["windows"\]'/)
  assert.match(sdk, /uses: .*main-regression.yml\n    with:\n      hosted: .*github.event_name == 'push'/)
  for (const text of [sdk,rn]) {
    if (text === sdk) {
    assert.match(text,/github-hosted\/Windows\/X64/)
    assert.match(text,/install_msvc_14_51.ps1[\s\S]*windows-tools.ps1/)
    assert.match(text,/local_delivery upload[\s\S]*if: always\(\) && github.event_name != 'push' && env.PORTABLE == 'true'/)
    }
    assert.match(text,/prefix \+ context.runId/)
  }
  const nested = rn.split('\n  native:\n')[1].split('\n    permissions:')[0]
  assert.match(nested, /!inputs.release_build_number && github.event_name == 'workflow_dispatch'/)
  assert.match(nested, /inputs.owner == 'hosted' &&\s+inputs.reviewed_sha == github.sha && inputs.release_build_number == format/)
  assert.doesNotMatch(sdk, /windows-ci-02|desktop_packet|desktop-(ready|accept|preflight)|g0-physical|Session 1|AXIOM_DESKTOP|nearcast-tx-release-service/)
  assert.match(sdk, /validate-windows:\n[\s\S]*?runs-on: windows-2025\n[\s\S]*?steps: \*producer-steps/)
  assert.match(sdk, /build_preview\.py --platform windows .*--output "%ROOT%\\packages"[\s\S]*WINDOWS_PROOF=[\s\S]*local_delivery windows/)
  assert.match(yaml('g0-physical'), /workflow_dispatch:/)
  for(const name of ['share','dispatch','receive'])
    assert.match(fs.readFileSync(path.join(root,'desktop',name+'.ps1'),'utf8'),/require-runner\.ps1/)
})

test('candidate uploads select declared files and expire, legacy packets stay encrypted',()=>{
  for (const text of [rn,yaml('rn-sdk-release')]) assert.doesNotMatch(text,/AXIOM_HANDOFF_KEY|AXIOM_XFER_|AXIOM_SEALED_IDENTITY/)
  const wrapper=yaml('sdk-preview-release')
  assert.equal((wrapper.match(/AXIOM_XFER_/g)||[]).length,2)
  assert.doesNotMatch(wrapper,/AXIOM_HANDOFF_KEY|secrets\s*\[|secrets:\s*inherit/)
  const outerPublish=yaml('release-recovery').split('\n  resume:\n')[1].split('\n  notify-recovery:\n')[0]
  assert.match(outerPublish,/AXIOM_SEALED_IDENTITY: \$\{\{ steps\.format\.outputs\.legacy == 'true' && secrets\.AXIOM_RELEASE_IDENTITY \|\| '' \}\}/)
  assert.match(outerPublish,/if: steps\.format\.outputs\.legacy == 'true'[\s\S]*age_tool\.py prepare/)
  assert.doesNotMatch(wrapper.split('\n  sdk:\n')[1].split('\n  publish-auto:\n')[0],/AXIOM_SEALED_IDENTITY/)
  const jobBody = name => sdk.split('\n  '+name+':\n')[1].split(/\n  \S/)[0]
  const credentials = jobBody('credentials')
  assert.match(credentials,/environment: .*github.event_name == 'push' && 'axiom-release-2122'/)
  assert.doesNotMatch(credentials,/AXIOM_SEALED_IDENTITY/)
  for (const name of ['publish','publish-protocol']) {
    assert.match(jobBody(name),/ - \*protocol-proof/)
    assert.match(jobBody(name),/AXIOM_EXPECTED_RECIPIENT: .*needs.identity.outputs.recipient/)
  }
  assert.match(jobBody('publish-mcp'),/ - name: Restore exactly the approved bytes/)
  for (const name of ['verify-release','publish','publish-web-first']) {
    assert.match(jobBody(name),/AXIOM_EXPECTED_RECIPIENT: .+outputs.recipient/)
    assert.match(jobBody(name),/AXIOM_SEALED_IDENTITY: .*secrets\.AXIOM_XFER_2122_/)
  }
  assert.match(rn,/environment: .*github.event_name == 'push' && 'axiom-transfer-2122'/)
  for (const job of ['protocol-candidate','build','build-windows','native-sdk','handoff','cleanup-delivery']) {
    const block=jobBody(job)
    if (['protocol-candidate','build'].includes(job)) assert.match(block,/environment: .*'axiom-transfer-2122'/)
    assert.doesNotMatch(block,/AXIOM_HANDOFF_KEY|AXIOM_XFER_|AXIOM_SEALED_IDENTITY|AXIOM_NPM_TOKEN/)
  }
  assert.match(sdk,/verify-release:\n    if: >-[\s\S]*?needs.handoff.outputs.proof[\s\S]*?    environment: .*'axiom-verify-2122'/)
  assert.match(sdk,/apple-relay:\n    needs: \[identity, native-sdk\][\s\S]*?runs-on: ubuntu-24\.04\n    environment: axiom-apple-relay[\s\S]*?python3 -I -B guard\/tools\/release\/local_delivery\.py relay-apple/)
  assert.doesNotMatch(rn, /AXIOM_STORE_TOKEN|secrets\.|manual-apple\.tar/)
  assert.match(sdk,/if: github.event_name == 'push'[\s\S]*registry_receipt.py --verify-push/)
  assert.match(sdk,/Verified protocol packet [\s\S]*exchange restore protocol-artifact/)
  assert.match(sdk,/python3 -m tools.release.release_assets/)
  for(const text of [sdk,rn]) {
    for (const upload of text.split('uses: actions/upload-artifact@').slice(1)) {
      const step=upload.split('\n      - ')[0]
      assert.match(step,/^[a-f0-9]{40}\n/)
      if (text === sdk && step.includes('name: axiom-release-batch-${{ github.run_attempt }}.json')) {
        assert.match(step,/path: \$\{\{ steps\.batch_manifest\.outputs\.manifest \}\}/)
        assert.match(step,/if-no-files-found: error[\s\S]*overwrite: false[\s\S]*retention-days: .*AXIOM_RELEASE_RETENTION_DAYS/)
        assert.doesNotMatch(step,/secrets\.|sealed\.age/)
        continue
      }
      if (text === rn && !step.includes('sealed.age')) {
        assert.match(step,/path: (w\$\{\{ github.run_id \}\}\/out\/install-(ios-(simulator-)?arm64|android-(x86_64|arm64-v8a))\/native-manifest.json|a\$\{\{ github.run_id \}\}\/verification\/evidence\/g0\/gt-g0-13)\n/)
        assert.match(step,/retention-days: 1(?:\n|$)/)
        assert.match(step,/if-no-files-found: error/)
        continue
      }
      assert.match(step,/path: \$\{\{ steps\.(?:candidate|web_artifact|desktop_artifact|native_artifact|collect|npm_artifact)\.outputs\.approved_files/)
      if (!step.includes('steps.npm_artifact.')) assert.match(step,/!contains\(github.ref, '-rc\.'\).*sealed\.age/)
      assert.match(step,/\n +retention-days: .*AXIOM_RELEASE_RETENTION_DAYS[\s\S]*if-no-files-found: error\n +overwrite: false/)
    }
    assert.match(text,/always\(\).*runner.environment == 'github-hosted'[\s\S]*'sealed-'/)
  }
})

test('automatic tags leave legacy publishers disabled and retain gated producers',()=>{
  const job = name => sdk.split('\n  '+name+':\n')[1].split(/\n  \S/)[0]
  const run = name => {
    const block=job(name), source=block.split('    if: >-\n')[1].split(/\n    \S/)[0]
      .replace(/needs\.([\w-]+)/g,"needs['$1']")
    const success={result:'success',outputs:{recipient:'release',owner:'hosted',apple:'03',selector:'"ubuntu-24.04"',proof:'proof',metadata:'metadata',web_packet:'web',windows_packet:'windows',apple_packet:'apple'}}
    const needs=Object.fromEntries(block.match(/needs: \[([^\]]+)\]/)[1].split(', ').map(key=>[key,success]))
    const github={event_name:'push',event:{inputs:{}},repository:'Mostorm-Labs/axiom',repository_id:'1306396623',actor:'alice',actor_id:'55',triggering_actor:'alice',run_attempt:2,workflow_sha:'abc',sha:'abc',ref:'refs/tags/v3.0.0',ref_protected:false}
    return new Function('github','needs','inputs','vars','cancelled','startsWith','return ('+source+')')(github,needs,{}, {},()=>false,(a,b)=>a.startsWith(b))
  }
  for (const name of ['publish','publish-npm','publish-mcp','publish-protocol']) assert.equal(run(name),false,name)
  for (const name of ['build-windows','native-sdk']) assert.equal(run(name),true,name)
  assert.match(job('build-windows'),/Recheck same-run regression before product signing/)
  assert.match(yaml('rn-execute'),/Require same-run regression before native staging/)
})

test('automatic native route tolerates only the intentional skipped source',()=>{
  const block=rn.split('\n  native:\n')[1].split(/\n  \S/)[0]
  const source=block.split('    if: >-\n')[1].split(/\n    \S/)[0].replaceAll('needs.source-gate',"needs['source-gate']")
  const evaluate=new Function('github','inputs','needs','vars','cancelled','startsWith','contains','fromJSON','format','return ('+source+')')
  const sha='089070f23af15765d5c68cb00df914ecc040537e'
  const github={repository:'Mostorm-Labs/axiom',event_name:'workflow_dispatch',ref:'refs/tags/v2.12.3',sha,
    run_attempt:1,run_number:253,actor:'luckievan',triggering_actor:'luckievan',
    event:{repository:{private:true},inputs:{publish_release:'true',reviewed_sha:sha}}}
  const inputs={owner:'hosted',target:'03',recipient:'recipient',reviewed_sha:sha,release_build_number:'253'}
  const run=(g=github,i=inputs,result='success',cancel=false)=>evaluate(g,i,{'source-gate':{result}}, {},()=>cancel,
    (a,b)=>a.startsWith(b),(a,b)=>a.includes(b),JSON.parse,(s,v)=>s.replace('{0}',v))
  // The source gate has already required auto=success and legacy=skipped.
  assert.equal(run(),true)
  for(const result of ['failure','cancelled','skipped']) assert.equal(run(github,inputs,result),false)
  assert.equal(run(github,inputs,'success',true),false)
  for(const patch of [{repository:'other/repo'},{ref:'refs/heads/main'},
    {event:{...github.event,inputs:{...github.event.inputs,reviewed_sha:'wrong'}}}])
    assert.equal(run({...github,...patch}),false)
  for(const patch of [{recipient:''},{reviewed_sha:'wrong'},{release_build_number:'252'},{target:'02'}])
    assert.equal(run(github,{...inputs,...patch}),false)
})

test('the first registry write still rechecks both source refs',()=>{
  const step=sdk.split('name: Recheck main and tag')[1].split('\n      - ')[0]
  assert.match(step,/commits\/refs\/heads\/main.*GITHUB_SHA/)
  assert.match(step,/commits\/\$GITHUB_REF.*GITHUB_SHA/)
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
  const repo={owner:'Mostorm-Labs',repo:'axiom'},sha='a'.repeat(40),ref='refs/tags/v2.12.2'
  const runId=190,actor='luckievan',eventName='push',repository={id:1306396623}
  const path='.github/workflows/sdk-preview-release.yml'
  const base={id:runId,path,run_attempt:1,run_number:42,head_sha:sha,head_branch:'v2.12.2',event:eventName,
    repository,head_repository:repository,actor:{login:actor},triggering_actor:{login:actor},status:'in_progress'}
  const proof=['common',runId,1,sha,ref].join(':')
  const simulate=async(role,overrides={},run={},drift='')=>{
    const env={ROLE:role,PROTECTED:'true',FORMAL:'true',POLICY:'hosted',CADENCE:'RELEASE',
      GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/'+path+'@'+ref,GITHUB_RUN_ATTEMPT:'1',PROOF:proof,
      CONTROL_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-route.yml@refs/heads/main',CONTROL_SHA:sha,
      RUNNER_ENVIRONMENT:'github-hosted',RUNNER_OS:'Linux',
      RUNNER_ARCH:'X64',AXIOM_BUILD_NUMBER:'42',...overrides}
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
    return new Function('github','needs','inputs','vars','startsWith','return '+source)(
      {event_name:'push',ref:'refs/tags/v2.12.2',event:{inputs:{}}},needs,{web_preview:'off'},{AXIOM_MAC_POLICY:'02'},(a,b)=>a.startsWith(b))
  }
  for (const [name,role] of [['mac-owner','owner-preflight'],['release-conformance','g0']]) {
    const call=job(name)
    assert.match(call,role==='g0' ? /needs: .*regression-proof/ : /needs: identity/)
    const args=Object.fromEntries(call.split('    with:\n')[1].trimEnd().split('\n').map(line=>{
      const [,key,value]=line.match(/^      (\w+): (.+)$/)
      return [key,value === "''" ? '' : evaluate(value)]
    }))
    assert.deepEqual(args,{role,evidence:role==='g0'?proof:'',policy:'hosted',build:'42',formal:true,cadence:'RELEASE',
      ...(role==='owner-preflight'?{}:{preview:false})})
    assert.match(direct,/runs-on: ubuntu-24.04/)
    needs[name]={outputs:await simulate(role,role==='g0'?{}:{PROOF:''})}
    assert.deepEqual(needs[name].outputs,role==='owner-preflight'?{owner:'hosted',policy:'hosted',selector:'"ubuntu-24.04"'}:{})
    for (const bad of [{PROTECTED:'false'},{FORMAL:'false'},{POLICY:'02'},{ROLE:'web'},{CADENCE:'NIGHTLY'},
      {CONTROL_SHA:'other'},{CONTROL_REF:ref},{GITHUB_RUN_ATTEMPT:'2'},{GITHUB_WORKFLOW_REF:'foreign'},
      {RUNNER_ENVIRONMENT:'self-hosted'},{RUNNER_OS:'Windows'},{RUNNER_ARCH:'ARM64'},
      {PROOF:role==='g0'?'':proof},{PROOF:proof.replace(':1:',':2:')},
      {PROOF:proof.replace('190','191')},{PROOF:proof.replace(ref,'other')},{PROOF:proof.replace(sha,'other')}])
      await assert.rejects(simulate(role,role==='g0'?bad:{PROOF:'',...bad}))
    for (const bad of [{id:2},{run_attempt:2},{run_number:43},{head_sha:'other'},{head_branch:'main'},
      {event:'workflow_dispatch'},{path:'other'},{actor:{}},{triggering_actor:{}},{status:'completed'},
      {repository:{}},{head_repository:{}}]) await assert.rejects(simulate(role,role==='g0'?{}:{PROOF:''},bad))
    for (const stale of [ref,'refs/heads/main']) await assert.rejects(simulate(role,role==='g0'?{}:{PROOF:''},{},stale))
  }
  await assert.rejects(simulate('g1'))
  assert.match(direct,/inputs.role == 'g0'[\s\S]*run: bash .github\/routing\/release-conformance.sh/)
  assert.match(job('release-semantic'),/github.event_name != 'push'/)
  assert.match(rn,/--core --semantic --target macos-arm64[\s\S]*--offline --status[\s\S]*run: bash .github\/routing\/semantic-check.sh/)
  assert.match(rn,/id: adapter[\s\S]*bash .github\/routing\/apple-adapter.sh[\s\S]*verify_files/)
})

// The full checkout is shared by the SDK resolver, RELEASE G1 and the
// self-hosted Metal regression. Check each consumer at its own step boundary.
function isolatedAppleSteps(workflow) {
  const start = '      - name: Isolate Apple reference and semantic evidence\n'
  const end = '      - name: Build the Apple verification workspace\n'
  const section = workflow.split(start)
  assert.equal(section.length, 2, 'one isolated checkout')
  const [isolated, apple] = section[1].split(end)
  assert.ok(apple, 'Apple reference must still run after G1 and G5')
  return (start + isolated).trimEnd().split(/\n(?=      - )/)
}

function verifyIsolatedApple(steps) {
  assert.deepEqual(steps.map(s => s.split('\n')[0].trim()), [
    '- name: Isolate Apple reference and semantic evidence',
    '- name: Resolve the locked macOS consumer',
    '- name: Run RELEASE semantic checks on macOS',
    '- name: Run G5 Metal and Apple host CTests'
  ])
  const [checkout, resolve, semantic, metal] = steps
  // A pinned checkout or command can still be present but skipped. Evaluate
  // all three prerequisites independently for each supported native route.
  const guards = [checkout, resolve, semantic].map(step => {
    const conditions = [...step.matchAll(/^        if: (.+)$/gm)]
    assert.equal(conditions.length, 1)
    return new Function('github', 'inputs', 'steps', 'startsWith', 'return (' + conditions[0][1] + ')')
  })
  const route = (event, ref, inputs, expected, outcome = 'skipped') => {
    const github = {event_name: event, ref, sha: 'tested', event: {inputs}}
    const steps = {candidate_reference: {outcome}}
    assert.deepEqual(guards.map(guard => guard(github, inputs, steps, (s, prefix) => s.startsWith(prefix))), expected)
  }
  const enabled = [true, true, true], disabled = [false, false, false]
  const publish = {publish_release: 'true', reviewed_sha: 'tested'}
  route('push', 'refs/heads/main', {}, enabled)
  route('push', 'refs/tags/v1', {}, enabled)
  route('workflow_dispatch', 'refs/tags/v1', publish, enabled)
  route('workflow_dispatch', 'refs/tags/v1', {...publish, reviewed_sha: 'other'}, disabled)
  route('workflow_dispatch', 'refs/tags/v1', {...publish, publish_release: 'false'}, disabled)
  route('workflow_dispatch', 'refs/heads/main', {role: 'apple', lane: 'local'}, enabled)
  route('pull_request', 'refs/pull/1/merge', {}, disabled)
  route('push', 'refs/heads/main', {}, [false, true, true], 'success')
  assert.doesNotMatch(checkout, /continue-on-error:|sparse-checkout:/)
  assert.match(checkout, /^        uses: actions\/checkout@d23441a48e516b6c34aea4fa41551a30e30af803$/m)
  assert.match(checkout, /^          ref: \$\{\{ github\.sha \}\}$/m)
  assert.match(checkout, /^          fetch-depth: 0$/m)
  assert.match(checkout, /^          persist-credentials: false\n          path: a\$\{\{ github\.run_id \}\}$/m)
  for (const step of [resolve, semantic, metal]) {
    assert.deepEqual(step.match(/^        working-directory: .*$/gm), ['        working-directory: a${{ github.run_id }}'])
    assert.doesNotMatch(step, /continue-on-error:/)
  }
  const commands = resolve.split('        run: |\n')[1]?.trimEnd().split('\n').map(line => line.trim())
  assert.deepEqual(commands, [
    'test "$(git rev-parse HEAD)" = "$GITHUB_SHA"',
    'test "$(git rev-parse --is-shallow-repository)" = false',
    'python .github/routing/core.py',
    'python tools/setup_build_environment.py --core --semantic --target macos-arm64 --github-env "$GITHUB_ENV" --facts-output out/ci-facts.json --status',
    'python tools/setup_build_environment.py --semantic --target macos-arm64 --offline --status'
  ])
  assert.match(semantic, /^        id: semantic$/m)
  assert.match(semantic, /^          SOURCE_SHA: \$\{\{ github\.sha \}\}$/m)
  assert.match(semantic, /^        run: bash \.github\/routing\/semantic-check\.sh$/m)
  assert.match(metal, /^        id: g5_apple$/m)
  assert.match(metal, /^        if: runner\.environment == 'self-hosted' && steps\.semantic\.outcome == 'success'$/m)
  assert.match(metal, /^        run: python -m tools\.ci\.target_checks g5_apple$/m)
  return commands.slice(0, 2).join('\n')
}

test('Mac regression rejects missing, misplaced or reordered G1 and Metal prerequisites', () => {
  const steps = isolatedAppleSteps(rn)
  verifyIsolatedApple(steps)
  for (const i of steps.keys()) {
    assert.throws(() => verifyIsolatedApple(steps.filter((_, j) => j !== i)), assert.AssertionError)
    if (i) {
      const swapped = steps.slice()
      swapped.splice(i - 1, 2, steps[i], steps[i - 1])
      assert.throws(() => verifyIsolatedApple(swapped), assert.AssertionError)
    }
  }
  const corrupt = (index, original, replacement) => {
    const broken = steps.slice()
    broken[index] = broken[index].replace(original, replacement)
    assert.notEqual(broken[index], steps[index])
    assert.throws(() => verifyIsolatedApple(broken), assert.AssertionError)
  }
  for (const i of [0, 1, 2]) corrupt(i, /^        if: .*$/m, '        if: false')
  corrupt(0, 'ref: ${{ github.sha }}', 'ref: main')
  corrupt(0, 'fetch-depth: 0', 'fetch-depth: 1')
  corrupt(0, 'persist-credentials: false', 'persist-credentials: true')
  corrupt(0, 'path: a', 'path: w')
  corrupt(0, 'with:', 'continue-on-error: true\n        with:')
  for (const i of [1, 2, 3]) corrupt(i, 'working-directory: a', 'working-directory: w')
  corrupt(1, 'git rev-parse HEAD', 'git rev-parse main')
  corrupt(1, ' --is-shallow-repository', '')
  corrupt(1, '        run: |\n', '        run: |\n          python .github/routing/core.py\n')
  corrupt(1, '--offline', '')
  corrupt(1, /^(          python tools\/setup_build_environment\.py --core.*)\n(          python tools\/setup_build_environment\.py --semantic.*)$/m, '$2\n$1')
  corrupt(2, 'semantic-check.sh', 'other.sh')
  corrupt(3, "steps.semantic.outcome == 'success'", 'true')
  corrupt(3, 'g5_apple\n', 'other\n')
  corrupt(3, 'run: python -m tools.ci.target_checks g5_apple', 'run: true')
})

test('isolated RELEASE G1 requires the pinned commit and full history before resolving tools', t => {
  const guard = verifyIsolatedApple(isolatedAppleSteps(rn))
  const root = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'mac-g1-'))
  t.after(() => fs.rmSync(root, {recursive:true, force:true}))
  const git = (...args) => {
    const result = spawnSync('git', ['-c','core.hooksPath=/dev/null','-c','commit.gpgSign=false',
      '-c','user.name=Fixture','-c','user.email=test@example.invalid', ...args], {cwd:root, encoding:'utf8'})
    assert.equal(result.status, 0, result.stderr)
    return result.stdout.trim()
  }
  git('init','-q','full')
  for (const msg of ['authority','candidate']) git('-C','full','commit','--allow-empty','-qm',msg)
  git('clone','--no-local','--depth=1','full','shallow')
  const head = git('-C','full','rev-parse','HEAD')
  const check = (dir, sha) => spawnSync('bash',['-ec',guard],{
    cwd:path.join(root,dir), env:{...process.env, GITHUB_SHA:sha}
  }).status
  assert.equal(check('full', head), 0)
  assert.notEqual(check('full', git('-C','full','rev-parse','HEAD^')), 0)
  assert.notEqual(check('shallow', head), 0)
  // Standalone G1 validation checkout (including retries) must also fetch full history and verify the pinned baseline descriptor.
  const valJob = rn.split('\n  validation:\n')[1]
  const fetchMatch = valJob.match(/with: &validation-source\n          ref: \$\{\{ github\.sha \}\}\n          fetch-depth: \$\{\{ ([^}]+) \}\}/)
  assert.ok(fetchMatch, 'validation-source must pin github.sha and a fetch-depth expression')
  const evalDepth = (expr, role) => new Function('inputs', `return (${expr})`)({role})
  // Guard against GitHub Actions falsy-zero trap (e.g. "inputs.role == 'g1' && 0 || 1" evaluates to 1).
  assert.equal(evalDepth("inputs.role == 'g1' && 0 || 1", 'g1'), 1)
  assert.equal(evalDepth(fetchMatch[1], 'g1'), 0)
  for (const nonG1 of ['protocol', 'web', '']) assert.equal(evalDepth(fetchMatch[1], nonG1), 1)
  // Initial checkout + both retry steps share *validation-source so retries preserve fetch-depth: 0 for G1.
  assert.match(valJob, /id: source\n        continue-on-error: true\n        uses: actions\/checkout@d23441a48e516b6c34aea4fa41551a30e30af803\n        with: &validation-source/)
  assert.match(valJob, /id: retry\n        if: steps\.source\.outcome == 'failure'\n        continue-on-error: true\n        uses: actions\/checkout@d23441a48e516b6c34aea4fa41551a30e30af803\n        with: \*validation-source/)
  assert.match(valJob, /name: Last checkout attempt\n        if: steps\.retry\.outcome == 'failure'\n        uses: actions\/checkout@d23441a48e516b6c34aea4fa41551a30e30af803\n        with: \*validation-source/)
  assert.equal((valJob.match(/with: \*validation-source/g) || []).length, 2)
  const baselineSha = 'e7a0581706b4e4370fd397ccffef81aa84e48a27'
  const baselineDigest = 'ca3d93f126d32f22d4972e8c019f16e7e6b41068a69db9cd09f9dbf2d5547239'
  const repoRoot = path.resolve(__dirname, '../../..')
  assert.match(fs.readFileSync(path.join(repoRoot, 'verification/tools/validate_semantic_contract.py'), 'utf8'),
    new RegExp(`G1_02R_BASELINE\\s*=\\s*"${baselineSha}"`))
  assert.match(fs.readFileSync(path.join(repoRoot, '.github/routing/semantic-check.sh'), 'utf8'),
    new RegExp(`${baselineDigest}  evidence-ci/g1-semantic-codec/descriptor-before-refreeze\\.pb`))
  assert.match(valJob, new RegExp(
    `Verify G1 commit history and pinned baseline descriptor[\\s\\S]*git rev-parse --is-shallow-repository[\\s\\S]*git cat-file -e ${baselineSha}\\^\\{commit\\}[\\s\\S]*git merge-base --is-ancestor ${baselineSha} HEAD[\\s\\S]*${baselineDigest}`))
  const valGuard = valJob.split('name: Verify G1 commit history and pinned baseline descriptor\n')[1].split('        run: |\n')[1].split('\n      - name: Stage pinned consumer inputs')[0]
  const runGuard = (script, dir, sha) => spawnSync('bash',['-ec',script],{cwd:path.join(root,dir), env:{...process.env, GITHUB_SHA:sha}}).status
  // Both full and shallow synthetic repos lack the pinned e7a05817 baseline commit and must fail closed.
  assert.notEqual(runGuard(valGuard, 'full', head), 0)
  assert.notEqual(runGuard(valGuard, 'shallow', head), 0)
  // Self-contained synthetic G1 repo works identically on shallow CI checkouts and full clones.
  git('init','-q','g1-full')
  const descriptorRel = 'schema/axiom/v1/descriptor/descriptor.lock.pb'
  const descriptorBytes = Buffer.from('synthetic-pinned-descriptor-v1\n')
  const descriptorDigest = require('node:crypto').createHash('sha256').update(descriptorBytes).digest('hex')
  fs.mkdirSync(path.join(root, 'g1-full', path.dirname(descriptorRel)), {recursive:true})
  fs.writeFileSync(path.join(root, 'g1-full', descriptorRel), descriptorBytes)
  git('-C','g1-full','add',descriptorRel)
  git('-C','g1-full','commit','-qm','pinned baseline')
  const synthBaseline = git('-C','g1-full','rev-parse','HEAD')
  git('-C','g1-full','commit','--allow-empty','-qm','candidate')
  const g1Head = git('-C','g1-full','rev-parse','HEAD')
  const mainBranch = git('-C','g1-full','rev-parse','--abbrev-ref','HEAD')
  // Create a non-ancestor orphan commit with the exact same descriptor blob to verify merge-base --is-ancestor.
  git('-C','g1-full','checkout','-q','--orphan','unrelated')
  git('-C','g1-full','commit','-qm','unrelated baseline')
  const orphanCommit = git('-C','g1-full','rev-parse','HEAD')
  git('-C','g1-full','checkout','-q',mainBranch)
  git('clone','--no-local','--depth=1','g1-full','g1-shallow')
  const synthGuard = valGuard.replaceAll(baselineSha, synthBaseline).replaceAll(baselineDigest, descriptorDigest)
  assert.equal(runGuard(synthGuard, 'g1-full', g1Head), 0)
  assert.notEqual(runGuard(synthGuard, 'g1-shallow', g1Head), 0)
  assert.notEqual(runGuard(synthGuard, 'g1-full', synthBaseline), 0)
  assert.notEqual(runGuard(valGuard.replaceAll(baselineSha, orphanCommit).replaceAll(baselineDigest, descriptorDigest), 'g1-full', g1Head), 0)
  assert.notEqual(runGuard(valGuard.replaceAll(baselineSha, synthBaseline).replaceAll(baselineDigest, '0'.repeat(64)), 'g1-full', g1Head), 0)
})

test('protected non-Apple work requires a hosted Linux x64 assignment before checkout', async () => {
  const env = {GITHUB_REPOSITORY:'Mostorm-Labs/axiom', GITHUB_REPOSITORY_ID:'1306396623',
    GITHUB_REF_PROTECTED:'true', GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@' + base.head_branch,
    RUNNER_OS:'Linux', RUNNER_ARCH:'X64', MAC_SCOPE:'hosted', RUNNER_ENVIRONMENT:'github-hosted',
    GITHUB_RUN_ATTEMPT:'1', MAC_JOB:'Build and verify web'}
  const check = patch => run({rest:{repos:{getCommit:async()=>({data:{sha:base.head_sha}})}}},
    {eventName:'push',ref:'refs/tags/'+base.head_branch,sha:base.head_sha},{},{env:{...env,...patch}})
  for (const MAC_JOB of ['protocol-candidate','Build and verify web','verify-release','publish',
    'publish-web-first','publish-mcp','publish-protocol','Notify WeCom of the SDK publication']) await check({MAC_JOB})
  for (const patch of [{RUNNER_OS:'macOS'},{RUNNER_ARCH:'ARM64'},{MAC_JOB:'native'},{GITHUB_RUN_ATTEMPT:'2'},
    {GITHUB_REF_PROTECTED:'false'},{RUNNER_ENVIRONMENT:'self-hosted'},{MAC_SCOPE:'pool'}])
    await assert.rejects(check(patch), /Unexpected protected Linux/)
  for (const MAC_JOB of ['protocol-candidate','Build and verify web','verify-release'])
    await check({MAC_JOB,GITHUB_REF_PROTECTED:'false',AUTOMATIC_PRODUCER:'true'})
  for (const MAC_JOB of ['publish','publish-mcp'])
    await assert.rejects(check({MAC_JOB,GITHUB_REF_PROTECTED:'false',AUTOMATIC_PRODUCER:'true'}), /Unexpected protected Linux/)
  // Manual protected Linux jobs require exact live main, CONTROL_SHA, CONTROL_REF, GITHUB_WORKFLOW_SHA, per-job mode and tree.
  const tree = 'e'.repeat(40)
  const controlRef = 'Mostorm-Labs/axiom/.github/workflows/sdk-execute.yml@refs/heads/main'
  const manualCheck = (patch={}, inputs={reviewed_sha:base.head_sha}, mainSha=base.head_sha, treeSha=tree, ref='refs/heads/main') => {
    const exported = {}
    return run(
      {rest:{repos:{getCommit:async()=>({data:{sha:mainSha, commit:{tree:{sha:treeSha}}}})}}},
      {eventName:'workflow_dispatch', ref, sha:base.head_sha, actor:'luckievan', payload:{inputs}},
      {exportVariable:(k,v)=>{exported[k]=v}},
      {env:{...env, GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@' + ref,
            GITHUB_WORKFLOW_SHA:base.head_sha, CONTROL_SHA:base.head_sha, CONTROL_REF:controlRef,
            MAC_JOB:'protocol-candidate', ...patch}}
    ).then(() => exported)
  }
  const webPub = {web_preview:'publish'}
  const protoVal = {protocol_validate:'true'}
  const protoPub = {protocol_publish:'true'}
  const pubTag = {publish_release:'true', reviewed_sha:base.head_sha}
  const tagRef = 'refs/tags/v2.11.0'
  const retry={AUTOMATIC_PRODUCER:'true',GITHUB_REF_PROTECTED:'false',MAC_JOB:'protocol-candidate'}
  assert.deepEqual(await manualCheck(retry,pubTag,base.head_sha,tree,tagRef), {AXIOM_EXPECTED_TREE:tree})
  await assert.rejects(manualCheck(retry,pubTag,base.head_sha,'bad',tagRef), /Untrusted protocol tag tree/)
  await assert.rejects(manualCheck(retry,pubTag,'1'.repeat(40),tree,tagRef), /Release tag changed/)
  for (const [MAC_JOB, inputs, ref] of [
    ['protocol-candidate', protoVal, 'refs/heads/main'],
    ['protocol-candidate', {...protoVal, reviewed_sha:base.head_sha}, 'refs/heads/main'],
    ['protocol-candidate', webPub, 'refs/heads/main'],
    ['protocol-candidate', pubTag, tagRef],
    ['Build and verify web', webPub, 'refs/heads/main'],
    ['Build and verify web', {reviewed_sha:base.head_sha, web_preview:'off'}, 'refs/heads/main'],
    ['Build and verify web', pubTag, tagRef],
    ['verify-release', {reviewed_sha:base.head_sha, web_preview:'off'}, 'refs/heads/main'],
    ['verify-release', pubTag, tagRef],
    ['publish-web-preview', webPub, 'refs/heads/main'],
    ['publish-protocol', protoPub, 'refs/heads/main'],
    ['publish-protocol', webPub, 'refs/heads/main'],
    ['publish-protocol', pubTag, tagRef],
    ['Notify WeCom of the SDK publication', webPub, 'refs/heads/main'],
    ['Notify WeCom of the SDK publication', {...webPub, reviewed_sha:base.head_sha}, 'refs/heads/main'],
    ['publish', pubTag, tagRef],
    ['publish-npm', pubTag, tagRef],
    ['publish-mcp', pubTag, tagRef],
  ]) {
    assert.deepEqual(await manualCheck({MAC_JOB}, inputs, base.head_sha, tree, ref), {AXIOM_EXPECTED_TREE: tree})
  }
  // Strict per-caller rejections: publish-npm never on main/push/web_preview; notify-wecom never on push/tag/protocol_validate; single never admitted.
  await assert.rejects(check({MAC_JOB:'publish-npm'}), /Unexpected protected Linux/)
  await assert.rejects(check({MAC_JOB:'publish-web-preview'}), /Unexpected protected Linux/)
  for (const [MAC_JOB, inputs, ref] of [
    ['publish-npm', {publish_release:'true', reviewed_sha:base.head_sha}, 'refs/heads/main'],
    ['publish-npm', {publish_release:'true'}, tagRef],
    ['publish-npm', webPub, 'refs/heads/main'],
    ['publish-web-first', pubTag, tagRef],
    ['Notify WeCom of the SDK publication', protoVal, 'refs/heads/main'],
    ['Notify WeCom of the SDK publication', pubTag, tagRef],
    ['protocol-candidate', {web_preview:'single'}, 'refs/heads/main'],
    ['Build and verify web', {web_preview:'single'}, 'refs/heads/main'],
    ['verify-release', {}, 'refs/heads/main'],
  ]) {
    await assert.rejects(manualCheck({MAC_JOB}, inputs, base.head_sha, tree, ref), /Unreviewed Linux coordinator/)
  }
  for (const bad of [{CONTROL_SHA:'other'},{CONTROL_SHA:''},{CONTROL_REF:'other'},{GITHUB_WORKFLOW_SHA:'other'},{GITHUB_REF_PROTECTED:'false'}])
    await assert.rejects(manualCheck(bad, protoVal))
  await assert.rejects(manualCheck({}, protoVal, 'moved'), /Unreviewed Linux coordinator/)
  await assert.rejects(manualCheck({}, protoVal, base.head_sha, ''), /Missing main tree/)
  const protoJob = sdk.split('\n  protocol-candidate:\n')[1].split('\n  credentials:\n')[0]
  assert.match(protoJob, /runs-on: ubuntu-24\.04\n/)
  assert.match(protoJob, /git rev-parse 'HEAD\^\{tree\}'/)
  assert.match(protoJob, /test "\$GITHUB_REF_PROTECTED" = true[\s\S]*test -n "\$AXIOM_STORE_TOKEN"[\s\S]*portable_delivery PUT protocol/)
  const unprotJob = sdk.split('\n  protocol-validate-check:\n')[1].split('\n  protocol-candidate:\n')[0]
  assert.match(unprotJob, /runs-on: ubuntu-24\.04\n/)
  assert.doesNotMatch(unprotJob, /secrets\.|environment:|AXIOM_STORE_TOKEN:|portable_delivery|Verified protocol SHA256|upload-artifact/)
  // Trusted control staging must happen from guard/ BEFORE target checkout, and target execution must never receive github.token.
  assert.ok(unprotJob.indexOf('guard/tools/release/stage_locked_assets.py') > 0)
  assert.ok(unprotJob.indexOf('guard/tools/release/stage_locked_assets.py') < unprotJob.indexOf('path: w${{ github.run_id }}'))
  assert.match(unprotJob, /python3 -I -B guard\/tools\/release\/stage_locked_assets\.py --semantic-only linux-x86_64[\s\S]*rm -rf guard/)
  assert.doesNotMatch(unprotJob.split('path: w${{ github.run_id }}')[1], /github\.token|READ_TOKEN:/)
  assert.match(unprotJob.split('path: w${{ github.run_id }}')[1], /unset GH_TOKEN GITHUB_TOKEN READ_TOKEN AXIOM_STORE_TOKEN/)
  // Replay the credential-free protocol-validate-check pre-checkout script on unprotected main and feature branches.
  const unprotScript = unprotJob.split('          script: |\n')[1].split('\n      - uses: actions/setup-python')[0]
  const unprotCheck = new AsyncFunction('github','context','core','process',unprotScript)
  const runUnprot = async (patch={}, inputs={protocol_validate:'true'}, ref='refs/heads/main', mainSha=base.head_sha, refSha=base.head_sha) => {
    const exported = {}
    await unprotCheck(
      {rest:{repos:{getCommit:async({ref:r})=>({data:{sha:r==='refs/heads/main'?mainSha:refSha, commit:{tree:{sha:tree}}}})}}},
      {eventName:'workflow_dispatch', ref, sha:base.head_sha, actor:'luckievan', payload:{inputs}},
      {exportVariable:(k,v)=>{exported[k]=v}},
      {env:{RUNNER_ENVIRONMENT:'github-hosted', RUNNER_OS:'Linux', RUNNER_ARCH:'X64',
            GITHUB_REPOSITORY:'Mostorm-Labs/axiom', GITHUB_REPOSITORY_ID:'1306396623',
            GITHUB_RUN_ATTEMPT:'1', GITHUB_REF_PROTECTED:'false',
            GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+ref,
            GITHUB_WORKFLOW_SHA:base.head_sha, CONTROL_SHA:mainSha, CONTROL_REF:controlRef, ...patch}}
    )
    return exported
  }
  assert.deepEqual(await runUnprot(), {AXIOM_EXPECTED_TREE: tree})
  assert.deepEqual(await runUnprot({}, {protocol_validate:'true', reviewed_sha:base.head_sha}), {AXIOM_EXPECTED_TREE: tree})
  assert.deepEqual(await runUnprot({}, {protocol_validate:'true', reviewed_sha:base.head_sha}, 'refs/heads/feature', '1'.repeat(40), base.head_sha), {AXIOM_EXPECTED_TREE: tree})
  for (const bad of [
    [{GITHUB_REF_PROTECTED:'true'}], [{CONTROL_SHA:'other'}], [{CONTROL_REF:'other'}], [{GITHUB_WORKFLOW_SHA:'other'}],
    [{}, {protocol_validate:'false'}], [{}, {protocol_validate:'true', web_preview:'single'}],
    [{}, {protocol_validate:'true', publish_release:'true'}],
    [{}, {protocol_validate:'true'}, 'refs/heads/feature'],
    [{}, {protocol_validate:'true'}, 'refs/heads/main', 'moved', base.head_sha],
  ]) await assert.rejects(runUnprot(...bad))
  // Verify hosted-linux.sh allows only DELIVER=false protocol-validate-check when unprotected, rejecting all other unprotected jobs.
  const hostedGuard = fs.readFileSync(path.join(root,'routing/hosted-linux.sh'),'utf8').split('test "$(git rev-parse HEAD)"')[0]
  const checkHostedGuard = extra => spawnSync('/bin/bash',['-ec',hostedGuard],{env:{
    RUNNER_ENVIRONMENT:'github-hosted', RUNNER_OS:'Linux', RUNNER_ARCH:'X64',
    GITHUB_EVENT_NAME:'workflow_dispatch', GITHUB_ACTOR:'luckievan', GITHUB_TRIGGERING_ACTOR:'luckievan',
    GITHUB_RUN_ATTEMPT:'1', GITHUB_REF:'refs/heads/main', GITHUB_REF_PROTECTED:'false',
    GITHUB_SHA:base.head_sha, GITHUB_WORKFLOW_SHA:base.head_sha,
    GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@refs/heads/main',
    GITHUB_JOB:'protocol-validate-check', DELIVER:'false', ...extra}}).status === 0
  assert.equal(checkHostedGuard({}), true)
  assert.equal(checkHostedGuard({DELIVER:'true'}), false)
  assert.equal(checkHostedGuard({GITHUB_JOB:'protocol-candidate'}), false)
  assert.equal(checkHostedGuard({GITHUB_JOB:'protocol-candidate', GITHUB_REF_PROTECTED:'true'}), true)
  const wecomJob = sdk.split('\n  notify-wecom:\n')[1].split('\n  recover-246:\n')[0]
  assert.match(wecomJob, /CONTROL_SHA: \$\{\{ fromJSON\(toJSON\(job\)\)\.workflow_sha \}\}/)
  assert.match(wecomJob, /CONTROL_REF: \$\{\{ fromJSON\(toJSON\(job\)\)\.workflow_ref \}\}/)
  assert.match(wecomJob, /- \*verify-manual-tree/)
  assert.match(wecomJob, /sdk \/ Notify WeCom of the SDK publication/)
})

test('always clean on the same hosted machine and never certify a failed removal', async t => {
  const extract = text => text.split('Check removal on this hosted producer even on cancellation\n')[1]
    .split('          script: |\n')[1].split('core.setOutput(\'proof\',proof)')[0] + "core.setOutput('proof',proof)"
  assert.match(extract(rn),/if \(process.env.RUNNER_ENVIRONMENT === 'github-hosted'\)/)
  for (const text of [rn,sdk])
    assert.match(text,/id: cleanup\n +if: always\(\) && .*github.event_name == 'push'.*runner.environment == 'github-hosted'/)
  assert.equal((sdk.match(/- \*local-cleanup/g)||[]).length,2)
  const execute = new AsyncFunction('process','context','core','require',extract(rn))
  const tmp = fs.mkdtempSync(path.join(require('node:os').tmpdir(),'cleanup-'))
  t.after(()=>fs.rmSync(tmp,{force:true,recursive:true}))
  const env = {RUNNER_TEMP:tmp,GITHUB_WORKSPACE:tmp,GITHUB_RUN_ATTEMPT:'1',GITHUB_JOB:'native',RUNNER_NAME:'fixture'}
  const ctx = {runId:42,sha:'a'.repeat(40)}
  const logs=[], receipts=[]
  const core = {summary:{addRaw(line){logs.push(line);return this},write:async()=>{}},
    setOutput:(name,value)=>receipts.push([name,value])}
  const prepare = name => fs.mkdirSync(path.join(tmp,name),{recursive:true})
  for (const name of ['w42','a42','w43','axiom-delivery-42','sealed-42','sdk-42','mirror-42','axiom-tools-42']) prepare(name)
  const faulty = {...fs,rmSync:(p,opts)=>{
    if (p.endsWith('w42')) throw Error('busy')
    return fs.rmSync(p,opts)
  }}
  await assert.rejects(execute({env},ctx,core,m=>m==='node:fs'?faulty:require(m)),/Incomplete local cleanup/)
  assert.deepEqual(receipts,[])
  assert.deepEqual(fs.readdirSync(tmp).sort(),['w42','w43'])
  await execute({env},ctx,core,require)
  assert.deepEqual(receipts,[['proof','42:1:'+ctx.sha+':native']])
  assert.deepEqual(fs.readdirSync(tmp),['w43'])
  assert.equal(logs.length,2)
})

test('cleanup aggregation rejects another attempt, missing receipts and cancellations',()=>{
  const script=sdk.split('  cleanup-delivery:\n')[1].split("<<'PYTHON'\n")[1].split('\n          PYTHON')[0]
    .replace(/^          /gm,'')
  const sha='c'.repeat(40)
  const aggregate = needs => spawnSync('python3',['-c',script],{env:{...process.env,RESULTS:JSON.stringify(needs),
    GITHUB_EVENT_NAME:'push',GITHUB_RUN_ID:'42',GITHUB_RUN_ATTEMPT:'1',GITHUB_SHA:sha}})
  const run = needs => aggregate(needs).status
  const jobs = ['build','build-windows','native-sdk','protocol-candidate','verify-release']
  const needs = Object.fromEntries(jobs.map(name=>[name,{result:'success',
    outputs:{cleanup:'42:1:'+sha+':'+(name==='native-sdk'?'native':name)}}]))
  assert.equal(run(needs),0)
  const later = Object.fromEntries(jobs.map(name=>[name,{result:'success',
    outputs:{cleanup:'42:2:'+sha+':'+(name==='native-sdk'?'native':name)}}]))
  const laterResult=spawnSync('python3',['-c',script],{env:{...process.env,RESULTS:JSON.stringify(later),
    GITHUB_EVENT_NAME:'push',GITHUB_RUN_ID:'42',GITHUB_RUN_ATTEMPT:'2',GITHUB_SHA:sha}})
  assert.equal(laterResult.status,0)
  // A producer can clean its own files successfully and still fail G1.
  const failed = {...needs, 'native-sdk':{...needs['native-sdk'],result:'failure'},
    'verify-release':{result:'skipped',outputs:{}}}
  assert.match(aggregate(failed).stderr.toString(), /Unsuccessful producer or verifier native-sdk/)
  assert.match(aggregate({...failed,'native-sdk':{result:'failure',outputs:{}}}).stderr.toString(),
    /Missing local cleanup proof for native-sdk/)
  for (const name of jobs) {
    for (const patch of [{result:'failure'},{result:'cancelled'},{result:'skipped'},
      {outputs:{}},{outputs:{cleanup:needs[name].outputs.cleanup.replace('42:1','42:2')}}])
      assert.notEqual(run({...needs,[name]:{...needs[name],...patch}}),0)
  }
})

test('CI-01 requires a single live assignment and an unchanged main ancestor before checkout', async()=>{
  const body = sdk.split('      - name: Require live main and tag before checkout')[1]
    .split('          script: |\n')[1].split('      - name: Checkout trusted producer admission control')[0]
  const verify = new AsyncFunction('github','context','process','setTimeout',body)
  const ctx = {runId:77,sha:'abc',ref:'refs/tags/v9.8.7'}
  const job = {id:9,run_id:77,run_attempt:1,runner_id:464,runner_name:'windows-ci-01',
    runner_group_name:'windows-build-signing',head_sha:'abc',status:'in_progress',name:'sdk / Build and verify windows',
    labels:['self-hosted','Windows','X64','build','windows-ci-01']}
  const check = (jobs,stale,auto=false,comparison='ahead') => verify({
    request:async()=>({data:{total_count:jobs.length,jobs}}),
    rest:{repos:{getCommit:async({ref})=>({data:{sha:ref===stale?'old':ctx.sha}}),
      compareCommitsWithBasehead:async()=>({data:{status:comparison,base_commit:{sha:ctx.sha},merge_base_commit:{sha:ctx.sha}}})}}
  },ctx,{env:{AXIOM_AUTO_WINDOWS:auto?'true':'false',GITHUB_RUN_ATTEMPT:'1'}},fn=>fn())
  await check([job])
  for (const rows of [[],[job,job],...Object.keys(job).map(key=>[{...job,[key]:'wrong'}])])
    await assert.rejects(check(rows))
  for (const ref of ['refs/heads/main',ctx.ref]) await assert.rejects(check([job],ref))
  await check([job], 'refs/heads/main', true)
  await assert.rejects(check([job], 'refs/heads/main', true, 'diverged'))
  await assert.rejects(check([job], ctx.ref, true))
  let calls = 0
  const flaky = {request:async()=>({data:{total_count:1,jobs:[job]}}),rest:{repos:{
    getCommit:async()=>{ calls++; if (calls < 3) throw Object.assign(new Error('fetch failed'),{status:500}); return {data:{sha:ctx.sha}} },
    compareCommitsWithBasehead:async()=>{ throw Error('unexpected') }}}}
  const env = {env:{AXIOM_AUTO_WINDOWS:'true',GITHUB_RUN_ATTEMPT:'1'}}
  await verify(flaky,ctx,env,fn=>fn())
  assert.equal(calls,4)
  for (const error of [Object.assign(new Error('fetch failed'),{status:403}),
    Object.assign(new Error('denied'),{response:{status:401}}), new Error('unknown')]) {
    calls=0; flaky.rest.repos.getCommit=async()=>{calls++; throw error}
    await assert.rejects(verify(flaky,ctx,env,fn=>fn()),/CI-01 read failed/)
    assert.equal(calls,1)
  }
  calls=0; flaky.rest.repos.getCommit=async()=>{calls++; throw new Error('fetch failed')}
  await assert.rejects(verify(flaky,ctx,env,fn=>fn()),/CI-01 read failed/)
  assert.equal(calls,3)
  for (const status of [429,500,502,503,504]) {
    calls=0; flaky.rest.repos.getCommit=async()=>{
      if (++calls===1) throw Object.assign(new Error('temporary'),{response:{status}})
      return {data:{sha:ctx.sha}}
    }
    await verify(flaky,ctx,env,fn=>fn())
    assert.equal(calls,3)
  }
  calls=0; flaky.rest.repos.getCommit=async()=>{calls++; return {data:{sha:'wrong'}}}
  await assert.rejects(verify(flaky,ctx,env,fn=>fn()),/Release tag changed/)
  assert.equal(calls,2) // one tag and one main read; no content retries
})

test('protected Apple admission binds the live main, tag, control, tree and unique job',async()=>{
  const native = new AsyncFunction('github','context','core','process','setTimeout',verifier(rn))
  const sha = 'a'.repeat(40), tree = 'b'.repeat(40)
  const ctx = {runId:77,sha,ref:'refs/tags/v1.2.3',actor:'luckievan',eventName:'push'}
  for (const [host,label,scope] of [[mac,'axiom-delivery-490','02'],[gin,'mac-ci-arm64-03','03']]) {
    const job = {...base,...host,run_id:77,head_branch:'v1.2.3',head_sha:sha,
      labels:[...base.labels,label],name:'sdk / native-sdk / native (apple)'}
    async function check(vars={},change={},revision=sha) {
      const env = {GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+ctx.ref,
        GITHUB_REPOSITORY:'Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID:'1306396623',GITHUB_RUN_ATTEMPT:'1',
        GITHUB_REF_NAME:job.head_branch,MAC_JOB:'native-sdk / native (apple)',MAC_SCOPE:scope,
        GITHUB_REF_PROTECTED:'true',GITHUB_WORKFLOW_SHA:sha,CONTROL_SHA:sha,RUNNER_NAME:host.runner_name,
        RUNNER_ENVIRONMENT:'self-hosted',RUNNER_OS:'macOS',RUNNER_ARCH:'ARM64',...vars}
      const output = {}
      await native({rest:{repos:{getCommit:async({ref})=>({data:{
        sha:ref===ctx.ref?sha:revision,commit:{tree:{sha:tree}}}})}},
        request:async()=>({data:{total_count:1,jobs:[{...job,...change}]}})},ctx,
        {info(){},exportVariable:(k,v)=>{output[k]=v}},{env},fn=>fn())
      assert.equal(output.AXIOM_NATIVE_TREE,tree)
      assert.equal(output.AXIOM_RELEASE_MAC_ID,String(host.runner_id))
    }
    await check()
    await check({MAC_SCOPE:'pool'},{labels:base.labels})
    await assert.rejects(check({}, {}, 'moved'))
    for (const change of [{CONTROL_SHA:'old'},{GITHUB_WORKFLOW_SHA:'old'},{GITHUB_REF_PROTECTED:'false'},
      {GITHUB_RUN_ATTEMPT:'2'},{MAC_SCOPE:scope==='02'?'03':'02'}]) await assert.rejects(check(change))
    for (const change of [{runner_group_id:2},{runner_id:123},{status:'completed'},{labels:base.labels},
      {head_sha:'other'},{run_id:9},{head_branch:'main'}]) await assert.rejects(check({},change))
  }
})

test('automatic Apple admission binds CI-03 and accepts only unchanged tag and main ancestry',async()=>{
  const native = new AsyncFunction('github','context','core','process','setTimeout',verifier(rn))
  const sha='a'.repeat(40), control='b'.repeat(40), main='c'.repeat(40), tree='d'.repeat(40)
  const ctx={runId:77,sha,ref:'refs/tags/v1.2.3',actor:'alice',eventName:'push'}
  const job={...base,...gin,run_id:77,head_branch:'v1.2.3',head_sha:sha,
    labels:[...base.labels,'mac-ci-arm64-03'],name:'sdk / native-sdk / native (apple)'}
  const env={GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+ctx.ref,
    GITHUB_REPOSITORY:'Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID:'1306396623',GITHUB_RUN_ATTEMPT:'1',
    GITHUB_REF_NAME:'v1.2.3',MAC_JOB:'native-sdk / native (apple)',MAC_SCOPE:'03',AXIOM_AUTO_APPLE:'true',
    GITHUB_REF_PROTECTED:'false',GITHUB_WORKFLOW_SHA:sha,CONTROL_SHA:control,
    CONTROL_REF:'Mostorm-Labs/axiom/.github/workflows/rn-execute.yml@refs/heads/main',
    RUNNER_NAME:gin.runner_name,RUNNER_ENVIRONMENT:'self-hosted',RUNNER_OS:'macOS',RUNNER_ARCH:'ARM64'}
  async function check({tag=sha, status='ahead', jobChange={}, envChange={}}={}) {
    const out={}
    const github={rest:{repos:{getCommit:async({ref})=>({data:{sha:ref===ctx.ref?tag:main,commit:{tree:{sha:tree}}}}),
      compareCommitsWithBasehead:async({basehead})=>({data:{status,base_commit:{sha:basehead.split('...')[0]},
        merge_base_commit:{sha:basehead.split('...')[0]}}})}},
      request:async()=>({data:{total_count:1,jobs:[{...job,...jobChange}]}})}
    await native(github,ctx,{info(){},exportVariable:(k,v)=>{out[k]=v}},{env:{...env,...envChange}},fn=>fn())
    return out
  }
  const out=await check()
  assert.equal(out.AXIOM_NATIVE_TREE,tree)
  assert.equal(out.AXIOM_RELEASE_MAC_ID,'666')
  for (const change of [{tag:main},{status:'diverged'},{jobChange:{runner_id:490}},
    {envChange:{CONTROL_REF:'other'}},{envChange:{GITHUB_WORKFLOW_SHA:main}}]) await assert.rejects(check(change))
})

test('all self-hosted RN validation and owner jobs reject non-main or drifted refs before checkout', async()=>{
  const native = new AsyncFunction('github','context','core','process','setTimeout',verifier(rn))
  const sha = 'a'.repeat(40), tree = 'b'.repeat(40)
  for (const [role, ref, head_branch] of [
    ['local protocol', 'refs/heads/main', 'main'],
    ['local web', 'refs/heads/main', 'main'],
    ['local g0', 'refs/tags/v1.2.3', 'v1.2.3'],
    ['local owner', 'refs/heads/main', 'main'],
    ['local local-test', 'refs/heads/main', 'main']
  ]) {
    const job = {...base, ...gin, run_id:77, head_branch, head_sha:sha,
      labels:[...base.labels, 'mac-ci-arm64-03'], name:'rn / ' + role}
    async function check(vars={}, ctxPatch={}, mainSha=sha) {
      const ctx = {runId:77, sha, ref, actor:'github-actions[bot]', eventName:'workflow_dispatch', ...ctxPatch}
      const env = {GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@'+ctx.ref,
        GITHUB_REPOSITORY:'Mostorm-Labs/axiom', GITHUB_REPOSITORY_ID:'1306396623', GITHUB_RUN_ATTEMPT:'1',
        GITHUB_REF_NAME:ctx.ref.replace(/^refs\/(heads|tags)\//,''), MAC_JOB:role, MAC_SCOPE:'03',
        GITHUB_REF_PROTECTED:'true', GITHUB_WORKFLOW_SHA:sha, CONTROL_SHA:sha, RUNNER_NAME:gin.runner_name,
        RUNNER_ENVIRONMENT:'self-hosted', RUNNER_OS:'macOS', RUNNER_ARCH:'ARM64', ...vars}
      const output = {}
      await native({rest:{repos:{getCommit:async({ref:r})=>({data:{
        sha:r==='refs/heads/main'?mainSha:sha, commit:{tree:{sha:tree}}}})}},
        request:async()=>({data:{total_count:1,jobs:[{...job,head_branch:env.GITHUB_REF_NAME}]}})},
        ctx, {info(){}, exportVariable:(k,v)=>{output[k]=v}}, {env}, fn=>fn())
      assert.equal(output.AXIOM_NATIVE_TREE, tree)
      assert.equal(output.AXIOM_RELEASE_MAC_ID, '666')
    }
    await check()
    if (ref === 'refs/heads/main') {
      // Non-publish local validation on unprotected main is allowed only when live main, control and workflow SHA all match.
      await check({GITHUB_REF_PROTECTED:'false'})
    } else {
      await assert.rejects(check({GITHUB_REF_PROTECTED:'false'}), /Untrusted native revision/)
    }
    await assert.rejects(check({}, {ref:'refs/heads/feature'}), /Untrusted native revision/)
    await assert.rejects(check({CONTROL_SHA:'c'.repeat(40)}), /Untrusted native revision/)
    await assert.rejects(check({GITHUB_WORKFLOW_SHA:'c'.repeat(40)}), /Untrusted native revision/)
    await assert.rejects(check({}, {}, 'c'.repeat(40)), /Untrusted native revision/)
  }
  // Manual full delivery on main MUST still require GITHUB_REF_PROTECTED=true (never loosened).
  const manualJob = {...base, ...gin, run_id:77, head_branch:'main', head_sha:sha,
    labels:[...base.labels, 'mac-ci-arm64-03'], name:'sdk / native-sdk / native (apple)'}
  await assert.rejects(native(
    {rest:{repos:{getCommit:async()=>({data:{sha, commit:{tree:{sha:tree}}}})}},
     request:async()=>({data:{total_count:1, jobs:[manualJob]}})},
    {runId:77, sha, ref:'refs/heads/main', actor:'luckievan', eventName:'workflow_dispatch',
     payload:{inputs:{reviewed_sha:sha}}},
    {info(){}, exportVariable(){}},
    {env:{GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@refs/heads/main',
      GITHUB_REPOSITORY:'Mostorm-Labs/axiom', GITHUB_REPOSITORY_ID:'1306396623', GITHUB_RUN_ATTEMPT:'1',
      GITHUB_REF_NAME:'main', MAC_JOB:'native-sdk / native (apple)', MAC_SCOPE:'03',
      GITHUB_REF_PROTECTED:'false', GITHUB_WORKFLOW_SHA:sha, CONTROL_SHA:sha, RUNNER_NAME:gin.runner_name,
      RUNNER_ENVIRONMENT:'self-hosted', RUNNER_OS:'macOS', RUNNER_ARCH:'ARM64'}},
    fn=>fn()), /Unreviewed manual Apple producer/)
  assert.match(rn, /Validation tree changed[\s\S]*mac-capacity\.sh/)
})

test('reviewed manual coordinator binds current main and never dispatches a Mac probe', async()=>{
  const route = yaml('sdk-route')
  const body = route.split('      - id: linux\n')[1].split('          script: |\n')[1].split('\n      - id: route')[0]
  const bind = new AsyncFunction('github','context','core','process',body)
  const sha = 'b'.repeat(40), ref = 'refs/heads/main'
  const env = {GITHUB_REF_PROTECTED:'true', GITHUB_REPOSITORY_ID:'1306396623', CONTROL_SHA:sha,
    GITHUB_WORKFLOW_SHA:sha, GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+ref}
  async function check(overrides={}, reviewed_sha=sha, current=sha, extraInputs={}) {
    const result = {}
    await bind({rest:{repos:{getCommit:async()=>({data:{sha:current}})}}},
      {ref,sha,actor:'luckievan',payload:{inputs:{reviewed_sha,...extraInputs}}},
      {setOutput:(k,v)=>result[k]=v},{env:{...env,POLICY:'linux-pool',...overrides}})
    return result
  }
  for (const [target,policy] of [['pool','local-first'],['02','02'],['03','03'],['hosted','hosted']]) {
    assert.deepEqual(await check({POLICY:'linux-'+target}),{owner:'hosted',selector:'"ubuntu-24.04"',policy})
    assert.deepEqual(await check({POLICY:'linux-'+target},'',sha,{web_preview:'publish'}),{owner:'hosted',selector:'"ubuntu-24.04"',policy})
  }
  for (const extra of [{protocol_validate:'true'},{protocol_publish:'true'},{web_preview:'publish'}])
    assert.deepEqual(await check({POLICY:'linux-hosted'},'',sha,extra),{owner:'hosted',selector:'"ubuntu-24.04"',policy:'hosted'})
  await assert.rejects(check({POLICY:'linux-hosted'},'',sha,{web_preview:'single'}))
  await assert.rejects(check({POLICY:'linux-03'},'',sha,{web_preview:'single'}))
  await assert.rejects(check({POLICY:'linux-pool'},'',sha,{protocol_validate:'true'}))
  for (const bad of [{CONTROL_SHA:'other'},{GITHUB_REF_PROTECTED:'false'},{POLICY:'linux-any'}])
    await assert.rejects(check(bad))
  await assert.rejects(check({},''))
  await assert.rejects(check({},sha,'moved'))
  assert.match(route,/if: steps.linux.outcome == 'skipped'/)
  assert.match(route,/timeout-minutes: 355/)
  assert.match(rn,/timeout-minutes: .*inputs.role && 315 \|\| 360/)
})

test('all actions/github-script steps parse cleanly under the real action wrapper without parameter collisions', async () => {
  // actions/github-script@ed597411d8f924073f98dfc5c65a23a2325f34cd wraps every script in an AsyncFunction
  // with these injected parameters; top-level const/let/function declarations with the same names fail with SyntaxError.
  const injected = ['require', '__original_require__', '__webpack_require__', 'github', 'context', 'core', 'glob', 'io', 'exec']
  // Negative counterexamples: original failing declaration and every injected identifier must be rejected by the wrapper.
  assert.throws(
    () => new AsyncFunction(...injected, "const exec = require('node:child_process').execFileSync"),
    /SyntaxError|Identifier 'exec' has already been declared/)
  for (const name of ['github', 'context', 'core', 'glob', 'io', 'exec', 'require']) {
    assert.throws(() => new AsyncFunction(...injected, `const ${name} = 1`),
      new RegExp(`Identifier '${name}' has already been declared`))
  }
  const workflowDir = path.resolve(__dirname, '../../../.github/workflows')
  const files = fs.readdirSync(workflowDir).filter(f => f.endsWith('.yml')).sort()
  let totalUses = 0, inlineCount = 0, aliasCount = 0
  const rnScripts = new Map()
  for (const file of files) {
    const text = fs.readFileSync(path.join(workflowDir, file), 'utf8')
    const lines = text.split(/\r?\n/)
    const anchors = new Set([...text.matchAll(/\bwith:\s*&([A-Za-z0-9_-]+)/g)].map(m => m[1]))
    for (let i = 0; i < lines.length; i++) {
      const m = lines[i].match(/^(\s*)(-\s+)?uses:\s*actions\/github-script@/)
      if (!m) continue
      totalUses++
      const stepIndent = m[1].length + (m[2] ? m[2].length : 0)
      let stepName = ''
      for (let b = i - 1; b >= 0; b--) {
        const line = lines[b]
        if (line.trim() === '' || line.trim().startsWith('#')) continue
        const indent = line.match(/^(\s*)/)[1].length
        if (indent < m[1].length - 2) break
        const nm = line.match(/^\s*(?:-\s+)?name:\s*(.+)$/)
        if (nm) { stepName = nm[1].trim(); break }
        if (line.trim().startsWith('-')) break
      }
      let scriptLine = -1, blockScalar = false, inlineScript = null, aliasRef = null
      for (let j = i + 1; j < lines.length; j++) {
        const line = lines[j]
        if (line.trim() === '' || line.trim().startsWith('#')) continue
        const indent = line.match(/^(\s*)/)[1].length
        if (indent < stepIndent) break
        if (m[2] && indent === m[1].length && line.trim().startsWith('-')) break
        const am = line.match(/^\s*with:\s*\*([A-Za-z0-9_-]+)/)
        if (am) { aliasRef = am[1]; break }
        const sm = line.match(/^(\s*)script:\s*(.*)$/)
        if (sm) {
          scriptLine = j
          const rest = sm[2].trim()
          if (rest === '|' || rest === '|-' || rest === '|+') blockScalar = true
          else inlineScript = rest.replace(/^["']|["']$/g, '')
          break
        }
      }
      if (aliasRef) {
        assert.ok(anchors.has(aliasRef), `${file}:${i + 1} references unknown anchor *${aliasRef}`)
        aliasCount++
        continue
      }
      assert.notEqual(scriptLine, -1, `${file}:${i + 1} actions/github-script step is missing script:`)
      let script = ''
      if (blockScalar) {
        const keyIndent = lines[scriptLine].match(/^(\s*)/)[1].length
        let contentIndent = null
        const buf = []
        for (let k = scriptLine + 1; k < lines.length; k++) {
          const line = lines[k]
          if (line.trim() === '') { buf.push(''); continue }
          const indent = line.match(/^(\s*)/)[1].length
          if (indent <= keyIndent) break
          if (contentIndent === null) contentIndent = indent
          buf.push(line.slice(Math.min(contentIndent, indent)))
        }
        script = buf.join('\n')
      } else {
        script = inlineScript
      }
      inlineCount++
      assert.doesNotMatch(script, /\bvar\s+(?:require|github|context|core|glob|io|exec)\b/,
        `${file}:${scriptLine + 1} must not shadow injected actions/github-script parameters with var`)
      // Compile-only verification under the real action parameter list (never execute untrusted workflow scripts).
      assert.doesNotThrow(
        () => new AsyncFunction(...injected, script),
        `${file}:${scriptLine + 1} failed to parse under actions/github-script wrapper`)
      if (file === 'rn-execute.yml' && stepName) rnScripts.set(stepName, script)
    }
  }
  assert.ok(totalUses >= 40 && inlineCount >= 35 && inlineCount + aliasCount === totalUses)
  // Behavioral positive and fail-closed verification of both fixed rn-execute.yml pre-staging guards under the real wrapper.
  const sha = 'a'.repeat(40), tree = 'b'.repeat(40)
  for (const [name, expectedErr, checksHead] of [
    ['Check native capacity, tree and interpreter before staging', /Native tree changed/, false],
    ['Check validation host before staging', /Validation tree changed/, true],
  ]) {
    const script = rnScripts.get(name)
    assert.ok(script, `Missing rn-execute.yml step: ${name}`)
    const fn = new AsyncFunction(...injected, 'process', script)
    const runStub = async ({gitHead = sha, gitTree = tree, capError = null} = {}) => {
      const calls = [], exported = {}
      const fakeRequire = id => {
        if (id === 'node:path') return path
        if (id === 'node:child_process') {
          return {
            execFileSync: (cmd, args, opts) => {
              calls.push({cmd, args, cwd: opts?.cwd})
              if (cmd === '/usr/bin/git' && args[1] === 'HEAD') return gitHead + '\n'
              if (cmd === '/usr/bin/git' && args[1] === 'HEAD^{tree}') return gitTree + '\n'
              if (cmd === '/bin/bash' && args[0] === '.github/routing/mac-capacity.sh') {
                if (capError) throw capError
                return ''
              }
              throw Error('Unexpected command: ' + cmd)
            }
          }
        }
        if (id.endsWith('/.github/routing/main-mac-python.cjs')) return () => ({executable: '/stub/python3.12'})
        throw Error('Unexpected require: ' + id)
      }
      try {
        await fn(fakeRequire, fakeRequire, undefined, {}, {runId: 99, sha},
          {exportVariable: (k, v) => { exported[k] = v }}, {}, {}, {},
          {env: {AXIOM_NATIVE_TREE: tree}})
      } catch (err) {
        err.calls = calls
        err.exported = exported
        throw err
      }
      return {calls, exported}
    }
    const ok = await runStub()
    assert.deepEqual(ok.exported, {AXIOM_MAIN_PYTHON: '/stub/python3.12'})
    assert.ok(ok.calls.some(c => c.cmd === '/bin/bash' && c.args[0] === '.github/routing/mac-capacity.sh' && c.cwd.endsWith('w99')))
    await assert.rejects(runStub({gitTree: 'c'.repeat(40)}), err => {
      assert.match(err.message, expectedErr)
      assert.deepEqual(err.exported, {})
      assert.ok(!err.calls.some(c => c.cmd === '/bin/bash'))
      return true
    })
    if (checksHead) {
      await assert.rejects(runStub({gitHead: 'c'.repeat(40)}), err => {
        assert.match(err.message, expectedErr)
        assert.deepEqual(err.exported, {})
        assert.ok(!err.calls.some(c => c.cmd === '/bin/bash'))
        return true
      })
    }
    await assert.rejects(runStub({capError: Error('Insufficient disk')}), err => {
      assert.match(err.message, /Insufficient disk/)
      assert.deepEqual(err.exported, {})
      return true
    })
  }
})
