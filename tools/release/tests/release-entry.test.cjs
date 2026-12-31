const fs = require('node:fs')
const path = require('node:path')
const test = require('node:test')
const assert = require('node:assert/strict')
const read = file => fs.readFileSync(path.resolve(__dirname, '../../../.github/workflows', file + '.yml'), 'utf8')
const source = read('release-source').split('          script: |\n')[1]
const check = new (Object.getPrototypeOf(async function(){}).constructor)('github','context','process',source)
const version = 'a'.repeat(40), other = 'b'.repeat(40)
const tag = 'refs/tags/v2.12.2'
const repo = {owner:'Mostorm-Labs',repo:'axiom'}
const sdk = '.github/workflows/sdk-preview-release.yml', rn = '.github/workflows/rn-sdk-release.yml'
const repository = {id:1306396623}
const trusted = {login:'luckievan'}
const base = {repository,head_repository:repository,run_attempt:1,head_sha:version,actor:trusted,
  triggering_actor:trusted,path:sdk,event:'push',run_number:37,status:'in_progress',head_branch:'v2.12.2'}
function simulate({entry='sdk',event='workflow_dispatch',ref=tag,actor='luckievan',revision=version,
  main=version,resolved=version,wrapper='trusted',run={},parent={},env={},payload={}}={}) {
  const file = entry==='sdk'?sdk:rn
  const github = {rest:{actions:{getWorkflowRun:async ({run_id})=>({data:run_id===42?
    {...base,actor:{login:actor},triggering_actor:{login:actor},event,path:file,...run}:{...base,...parent}})},
    repos:{getCommit:async x=>({data:{sha:x.ref==='refs/heads/main'?main:resolved}}),
      getContent:async x=>({data:{sha:x.ref===main?'trusted':wrapper}})}}}
  return check(github,{repo,runId:42,sha:version,actor,eventName:event,ref,payload},
    {env:{ENTRY:entry,REVISION:revision,OPERATOR:'luckievan',GITHUB_RUN_ATTEMPT:'1',
      REF_PROTECTED:'true',GITHUB_WORKFLOW_SHA:version,
      CONTROL_SHA:main,CONTROL_REF:'Mostorm-Labs/axiom/.github/workflows/release-source.yml@refs/heads/main',
      GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/'+file+'@'+ref,...env}})
}
test('tag push and manual selection preserve caller SHA, including standalone RN',async()=>{
  await simulate({event:'push',revision:''})
  await simulate({ref:'refs/heads/main',revision:''})
  await simulate({main:other})
  await simulate({entry:'rn',main:other})
  await simulate({entry:'rn',revision:'main',ref:'refs/heads/main'})
  await simulate({entry:'rn',ref:'refs/heads/feature',main:other,env:{REF_PROTECTED:'false'}})
})
test('reject wrong wrapper, changed tag, stale input, fork, spoof and duplicate attempts',async()=>{
  for(const input of [{main:other,wrapper:'tampered'},{resolved:other},{event:'push',main:other},
    {event:'push',env:{REF_PROTECTED:'false'}},
    {event:'push',payload:{deleted:true}},{event:'push',payload:{forced:true}},{event:'pull_request'},
    {entry:'rn',payload:{inputs:{role:'owner'}}},{actor:'other'},{revision:other},{run:{head_repository:{id:99}}},{run:{path:rn}},
    {run:{head_sha:other}},{run:{run_attempt:2}},{env:{GITHUB_RUN_ATTEMPT:'2'}},{env:{GITHUB_WORKFLOW_SHA:other}},
    {env:{CONTROL_SHA:other}},{env:{CONTROL_REF:'refs/tags/v2.12.2'}},{env:{GITHUB_WORKFLOW_REF:'foreign'}},{ref:'refs/tags/not-a-version'},
    {entry:'rn',ref:'refs/heads/feature',payload:{inputs:{target:'03'}},main:other}])
    await assert.rejects(simulate(input))
})
test('bot dispatch requires exact matching parent before runner selection',async()=>{
  const child={entry:'rn',actor:'github-actions[bot]',payload:{inputs:{tag:version,parent:'9',role:'owner',lane:'local',build:'37'}}}
  await simulate(child)
  await simulate({...child,ref:'refs/heads/feature',main:other,env:{REF_PROTECTED:'false'},
    payload:{inputs:{tag:version,parent:'9',role:'protocol',lane:'hosted',build:'37'}},
    parent:{head_branch:'feature',event:'workflow_dispatch'}})
  // Non-publish local validation on live unprotected main succeeds only with exact main/control/wrapper binding.
  await simulate({...child,ref:'refs/heads/main',env:{REF_PROTECTED:'false'},
    payload:{inputs:{tag:version,parent:'9',role:'protocol',lane:'local',build:'37'}},
    parent:{head_branch:'main',event:'workflow_dispatch'}})
  await simulate({entry:'rn',ref:'refs/heads/main',env:{REF_PROTECTED:'false'},
    payload:{inputs:{target:'03'}}})
  for(const parent of [{path:rn},{run_number:38},{status:'completed'},{head_sha:other},{head_branch:'main'}])
    await assert.rejects(simulate({...child,parent}))
  for(const bad of [
    {ref:'refs/heads/feature',main:other,parent:{head_branch:'feature',event:'workflow_dispatch'},
      payload:{inputs:{tag:version,parent:'9',role:'protocol',lane:'local',build:'37'}}},
    {ref:'refs/heads/feature',main:version,env:{REF_PROTECTED:'false'},parent:{head_branch:'feature',event:'workflow_dispatch'},
      payload:{inputs:{tag:version,parent:'9',role:'web',lane:'local',build:'37'}}},
    {ref:'refs/heads/main',main:other,env:{REF_PROTECTED:'false'},parent:{head_branch:'main',event:'workflow_dispatch'},
      payload:{inputs:{tag:version,parent:'9',role:'protocol',lane:'local',build:'37'}}},
    {ref:'refs/heads/main',env:{REF_PROTECTED:'false',CONTROL_SHA:other},parent:{head_branch:'main',event:'workflow_dispatch'},
      payload:{inputs:{tag:version,parent:'9',role:'protocol',lane:'local',build:'37'}}},
    {main:other,payload:{inputs:{tag:version,parent:'9',role:'protocol',lane:'local',build:'37'}}},
    {env:{REF_PROTECTED:'false'}},
    {payload:{inputs:{tag:version,parent:'9',role:'unknown',lane:'hosted',build:'37'}}},
    {payload:{inputs:{tag:version,parent:'9',role:'protocol',lane:'blocked',build:'37'}}},
    {payload:{inputs:{tag:version,parent:'9',role:'apple',lane:'local',build:'0'}},parent:{path:rn}}])
    await assert.rejects(simulate({...child,...bad}))
})
test('only main workers own local jobs, outer workflows keep stable run identity',()=>{
  for(const [name,kind] of [['sdk-preview-release','sdk'],['rn-sdk-release','rn']]){
    const wrapper=read(name), body=read(kind+'-execute')
    assert.ok(wrapper.includes('uses: Mostorm-Labs/axiom/.github/workflows/'+kind+'-execute.yml@main'))
    assert.doesNotMatch(wrapper,/secrets: inherit/)
    const runnerJobs = wrapper.match(/^    runs-on: .+$/gm) || []
    assert.equal(runnerJobs.length, kind === 'sdk' ? 4 : 0)
    if (kind === 'sdk') for (const job of ['publish-auto','notify-auto','release-complete']) {
      const body = wrapper.split('\n  '+job+':\n')[1].split(/\n  \S/)[0]
      assert.match(body,/runs-on: ubuntu-24\.04/)
      if (job !== 'release-complete') assert.match(body,/environment: axiom-release-(publish|notify)/)
    }
    assert.match(body,/  workflow_call:/)
    assert.doesNotMatch(body,/^  (push|workflow_dispatch):/m)
    assert.match(body,/uses: .\/.github\/workflows\/release-source.yml/)
    assert.match(body,/ref: \$\{\{ github.sha \}\}/)
  }
  const sdkBody=read('sdk-execute')
  assert.match(sdkBody,/uses: .\/.github\/workflows\/rn-execute.yml/)
  assert.match(sdkBody,/cleanup-delivery:[\s\S]*always\(\)[\s\S]*runs-on: ubuntu-24.04[\s\S]*Missing local cleanup proof/)
  assert.equal(sdkBody.split('python3 -m tools.release.release_assets').length,2)
})

// Replay the workflow expressions with synthetic names, never credential values.
const store = 'AXIOM_STORE_TOKEN'
const publication = [store, 'AXIOM_NPM_TOKEN', 'WECOM_ROBOTS_KEY']
const recoveryHandoff = 'AXIOM_XFER_21012_B46104C949E7DE88E5553AC5222A11EF'
const handoff = 'AXIOM_XFER_2122_A6E53EE73D098BA7629DD73F37CA738E'
const markers = names => Object.fromEntries(names.map(name => [name, name]))
function bindings(file, job, keys) {
  const body = read(file).split('\n  '+job+':\n')[1].split(/\n  \S/)[0]
  const block = body.split(/^    secrets:\n/m)[1].split(/\n    \S/)[0]
  const rows = block.trimEnd().split(/\n(?=      \S)/).map(row => {
    const colon = row.indexOf(':')
    return [row.slice(0,colon).trim(), row.slice(colon+1).trim()]
  })
  assert.deepEqual(rows.map(([key]) => key).sort(), [...keys].sort())
  return Object.fromEntries(rows)
}

test('only the SDK wrapper forwards named secrets and RN receives zero secrets',()=>{
  for (const [name,count] of [['sdk-preview-release',5],['sdk-execute',1],['rn-execute',0],['rn-sdk-release',0]]) {
    const text = read(name)
    assert.doesNotMatch(text,/secrets:\s*inherit/)
    assert.equal((text.match(/^    secrets:/gm)||[]).length,count)
  }
  assert.doesNotMatch(read('rn-execute'), /AXIOM_STORE_TOKEN|secrets\./)
  const sdkExecution = read('sdk-execute')
  assert.doesNotMatch(sdkExecution,/\n  recover-241:/)
  const [normal, recovery, extra] = sdkExecution.split('\n  recover-246:\n')
  assert.equal(extra,undefined)
  assert.match(recovery,/environment: axiom-release-21012/)
  assert.match(recovery,/inputs.protocol_source_run == '52130757805'/)
  assert.match(recovery,/github.sha == '80e2cae11d3a967fcc48691b3d01761962dff553'/)
  assert.deepEqual([...recovery.matchAll(/secrets\.(AXIOM_XFER_\w+)/g)].map(m=>m[1]),[recoveryHandoff])
  assert.match(recovery,/AXIOM_SEALED_IDENTITY: .*github.event_name == 'workflow_dispatch' && github.ref == 'refs\/tags\/v2\.10\.12' && github.ref_protected && secrets\.AXIOM_XFER_21012_/)
  assert.ok(recovery.indexOf('age_tool.py prepare') < recovery.indexOf('AXIOM_SEALED_IDENTITY:'))
  const refs = [...normal.matchAll(/secrets\.(AXIOM_XFER_\w+)/g)]
  assert.deepEqual(refs.map(m=>m[1]),Array(6).fill(handoff))
  assert.doesNotMatch(sdkExecution,/secrets\s*\[|AXIOM_HANDOFF_KEY/)
  for (const line of normal.split('\n').filter(line=>line.includes('secrets.'+handoff))) {
    assert.match(line,/github.event_name == 'push'.*github.ref == 'refs\/tags\/v2\.12\.2' && github.ref_protected/)
  }
  for (const [file,keys] of [['sdk-execute',[...publication,handoff,recoveryHandoff,'AXIOM_WINDOWS_RELAY_IDENTITY','AXIOM_APPLE_RELAY_IDENTITY','AXIOM_RELEASE_IDENTITY']]]) {
    const declarations = bindings(file,'workflow_call',keys)
    for (const value of Object.values(declarations)) assert.equal(value,'required: false')
  }
})

test('sealed operations use staged age off Windows and the locked library on CI-01', () => {
  function job(file, name) {
    return read(file).split('\n  '+name+':\n')[1].split(/\n  \S/)[0]
  }
  function isolated(body, pattern = /if: github.event_name == 'push'/) {
    const steps = body.split(/^      - /m).filter(s => s.includes('age_tool.py prepare'))
    assert.equal(steps.length, 1)
    assert.match(steps[0], pattern)
    assert.match(steps[0], /timeout-minutes: 5\n/)
    assert.doesNotMatch(steps[0], /env:|secrets|token|continue-on-error/i)
  }
  const sdkJob = name => job('sdk-execute', name)
  isolated(sdkJob('protocol-candidate'))
  for (const [name, operation] of [
    ['protocol-candidate', 'tools.release.exchange seal'],
    ['build', 'tools.release.local_delivery windows'], ['verify-release', 'id: collect'],
    ['publish', 'AXIOM_SEALED_IDENTITY:'],
    ['publish-mcp', 'Restore exactly the approved bytes'], ['publish-web-first', '*protocol-proof'],
    ['publish-protocol', '*protocol-proof']
  ]) {
    const body = sdkJob(name)
    const stage = body.search(/- [*&]stage-age\n/)
    assert.ok(stage > body.indexOf('steps:') && stage < body.indexOf(operation), name)
  }
  const windows = sdkJob('build-windows')
  assert.match(windows, /round.ps1 signed[\s\S]*local_delivery windows[\s\S]*local_delivery upload/)
  assert.doesNotMatch(windows, /age_tool\.py prepare/)
  const wheels = fs.readFileSync(path.resolve(__dirname, '../../../.github/routing/windows-wheels.txt'), 'utf8')
  assert.match(wheels, /pyrage-1\.4\.0-cp310-abi3-win_amd64\.whl#sha256=/)
  const appleRelay = sdkJob('apple-relay')
  isolated(appleRelay, /python3 -I -B guard\/tools\/release\/age_tool\.py prepare/)
  assert.ok(appleRelay.indexOf('age_tool.py prepare') < appleRelay.indexOf('AXIOM_SEALED_IDENTITY:'))
  const native = job('rn-execute','native')
  isolated(native, /if: .*github.event_name == 'push'.*env.DELIVER == 'true'.*inputs.recipient != ''/)
  assert.ok(native.indexOf('age_tool.py prepare') < native.indexOf('tools.release.local_delivery apple'))
  const pr = job('p1-windows-native','windows-native')
  assert.match(pr, /age_tool\.py prepare\n[\s\S]+age_tool\.py offline\n/)
  assert.doesNotMatch(pr, /secrets\.|AXIOM_SEALED_IDENTITY/)
})

function forward(bindings, github, inputs, owner, secrets=markers(publication), vars={}) {
  const result = {}
  for (const [key,value] of Object.entries(bindings)) {
    const expression = value.match(/^(?:>-\s*)?\$\{\{([\s\S]+)\}\}$/)[1].replaceAll('needs.mac-owner','needs.owner')
    const evaluate = new Function('github','inputs','needs','secrets','vars','startsWith','return ('+expression+')')
    const context={sha:'abc',...github,event:{inputs:{publish_release:String(!!inputs.publish_release),reviewed_sha:inputs.reviewed_sha || ''}}}
    const passed = evaluate(context,inputs,{owner:{outputs:{owner}}},secrets,vars,(a,b)=>a.startsWith(b))
    if (passed) result[key] = passed
  }
  return result
}

test('registry credential is named only for eligible trusted tag admission',()=>{
  const entry = bindings('sdk-preview-release','shadow-admission',['AXIOM_NPM_TOKEN'])
  const secret = {AXIOM_NPM_TOKEN:'synthetic'}
  const push = {event_name:'push',ref:'refs/tags/v2.12.3',sha:'abc'}
  assert.deepEqual(forward(entry,push,{},null,secret),secret)
  const manual = {...push,event_name:'workflow_dispatch'}
  assert.deepEqual(forward(entry,manual,{publish_release:true,reviewed_sha:'abc'},null,secret),secret)
  for (const [event,inputs] of [[{...push,event_name:'pull_request'},{}],
      [{...push,ref:'refs/heads/main'},{}], [manual,{}],
      [manual,{publish_release:true,reviewed_sha:'wrong'}]])
    assert.deepEqual(forward(entry,event,inputs,null,secret),{})
  const shadow=read('tag-admission-shadow')
  assert.match(shadow,/environment: axiom-release-preflight/)
  assert.equal((shadow.match(/secrets\.AXIOM_NPM_TOKEN/g)||[]).length,1)
  assert.ok(shadow.indexOf('Verify main control and candidate before checkout') < shadow.indexOf('secrets.AXIOM_NPM_TOKEN'))
  assert.doesNotMatch(shadow,/secrets:\s*inherit|contents:\s*write/)
})

// A job-scoped environment supplies the value only for a name passed by the caller.
// Reproduce Build 234 with an available environment slot but no wrapper mapping.
test('the sealed release requires an exact caller binding and a nonempty, tag-scoped handoff',()=>{
  const entry = bindings('sdk-preview-release','sdk',[...publication,handoff])
  assert.doesNotMatch(read('sdk-preview-release') + read('sdk-execute'), /AXIOM_DESKTOP_|axiom-desktop-|desktop-(ready|accept|preflight)|desktop_packet/)
  const expression = read('sdk-execute').match(/^ +HANDOFF: (.+)$/m)[1]
  const push = {event_name:'push',ref:tag,ref_protected:true}
  const admitted = (mapping,value,event=push) => {
    const resolved = mapping[handoff] ? (forward({[handoff]:mapping[handoff]},event,{},null,{[handoff]:value})[handoff] || '') : ''
    return forward({HANDOFF:expression},event,{},null,{[handoff]:resolved}).HANDOFF===true
  }
  assert.match(entry[handoff],/!\(startsWith\(github.ref, 'refs\/tags\/v'\)/)
  assert.equal(admitted(entry,'fixture'),false)
  const missing = {...entry}
  delete missing[handoff]
  assert.equal(admitted(missing,'fixture'),false)
  assert.equal(admitted({...entry,[handoff]:'${{ secrets.AXIOM_NPM_TOKEN }}'},'fixture'),false)
  assert.equal(admitted(entry,''),false)
  for (const change of [{ref_protected:false},{ref:'refs/heads/main'},{ref:'refs/tags/v2.10.2'},
      {event_name:'workflow_dispatch'},{event_name:'pull_request'}])
    assert.equal(admitted(entry,'fixture',{...push,...change}),false)
})

test('publication references require protected publication, validation gets at most storage',()=>{
  const entry = bindings('sdk-preview-release','sdk',[...publication,handoff])
  const main = {event_name:'workflow_dispatch',ref:'refs/heads/main',ref_protected:true}
  const push = {...main,event_name:'push',ref:tag}
  for (const [event,inputs] of [[main,{web_preview:'publish'}],[main,{protocol_publish:true}]]) {
    const permitted = publication
    assert.deepEqual(forward(entry,event,inputs),markers(permitted))
    assert.deepEqual(forward(entry,{...event,ref_protected:false},inputs),{})
    for (const key of publication) {
      const rest = markers(permitted.filter(name=>name!==key))
      assert.deepEqual(forward(entry,event,inputs,null,rest),rest)
    }
  }
  assert.deepEqual(forward(entry,push,{},null,markers([...publication,handoff])),{})
  assert.deepEqual(forward(entry,{...main,ref:tag,sha:'abc'},{publish_release:true,reviewed_sha:'abc'},null,markers([...publication,handoff])),{})
  for (const inputs of [{},{protocol_validate:true}]) {
    assert.deepEqual(forward(entry,main,inputs),markers([store]))
  }
  assert.deepEqual(forward(entry,{...main,ref_protected:false},{}),markers([store]))
  // Unprotected protocol_validate never receives private store credentials.
  assert.deepEqual(forward(entry,{...main,ref_protected:false},{protocol_validate:true}),{})
  for (const inputs of [{publish_release:true},{protocol_publish:true},{web_preview:'publish'}])
    assert.deepEqual(forward(entry,{...main,ref:'refs/heads/topic'},inputs),{})
  for (const inputs of [{browser_probe_only:true},{web_preview:'validate'}])
    assert.deepEqual(forward(entry,main,inputs),{})
  const nativeCall = read('sdk-execute').split('\n  native-sdk:\n')[1].split(/\n  \S/)[0]
  assert.doesNotMatch(nativeCall, /secrets:|AXIOM_STORE_TOKEN/)
})

test('immutable asset reconciliation is guarded by exact tag and version',()=>{
  const body=read('sdk-execute').split('      - name: Publish immutable release')[1].split('      - name:')[0]
  assert.match(body,/test "\$GITHUB_REF_NAME" = "v\$version"[\s\S]*python3 -m tools.release.release_assets/)
  assert.doesNotMatch(body,/--clobber|gh release/)
})

test('registry input is isolated to protected main with the release operator',()=>{
  const pre = read('sdk-registry-check')
  assert.doesNotMatch(pre,/pull_request|secrets: inherit|AXIOM_NPM_TOKEN|write|http:\/\//)
  assert.match(pre,/environment: axiom-registry-read/)
  assert.match(pre,/secrets.AXIOM_NPM_READ_TOKEN/)
  const expr = pre.split('    if: >-\n')[1].split('    runs-on:')[0]
  const admit = new Function('github','vars','return (' + expr + ')')
  const gh = {repository_id:'1306396623',repository:'Mostorm-Labs/axiom',ref_protected:true,
    ref:'refs/heads/main',sha:version,workflow_sha:version,actor:trusted.login,triggering_actor:trusted.login,
    event:{repository:{private:false}},event_name:'workflow_dispatch',run_attempt:1}
  assert.equal(admit(gh,{}),true)
  for (const change of [{actor:'unknown',triggering_actor:'unknown'},{repository_id:'1'},{ref:tag},
    {workflow_sha:other},{event_name:'pull_request'},{run_attempt:2},{ref_protected:false},
    {triggering_actor:'other'}]) assert.equal(admit({...gh,...change},{}),false)
  const execution = read('sdk-execute')
  assert.doesNotMatch(execution+read('sdk-preview-release'),/AXIOM_RELEASE_APPROVAL/)
  const publish=execution.split('\n  publish:\n')[1].split('\n  publish-npm:')[0]
  const proof=publish.indexOf('*protocol-proof'), lookup=publish.indexOf('registry_preflight.py')
  assert.ok(proof>0 && lookup>proof && publish.indexOf('python3 -m tools.release.release_assets')>lookup)
  assert.match(publish,/needs.identity.outputs.first_publish/)
  assert.match(execution,/protocol_run\.py[\s\S]*--job "\$SOURCE_RUN" "\$SOURCE_SHA"/)
  assert.equal(execution.split('*protocol-proof').length-1,3)
})

test('only the same operator and SHA can carry a completed pre-tag check forward',async()=>{
  const proof = require('../../../.github/routing/registry-proof.cjs')
  const first = '@mostorm/axiom-protocol@1.2.3,@mostorm/axiom-mcp@0.1.1'
  const pre = {...base,id:42,head_branch:'main',path:'.github/workflows/sdk-registry-check.yml',
    event:'workflow_dispatch',display_title:'Axiom npm preflight / '+first,updated_at:'2026-01-01T00:00:00Z',
    status:'completed',conclusion:'success'}
  const job = {run_id:42,run_attempt:1,head_sha:version,runner_id:77,status:'completed',conclusion:'success',
    name:'check',steps:[{name:'Check exact versions without publishing',conclusion:'success'}]}
  const context = {repo, actor:trusted.login, runId:43,sha:version}
  function simulate(run={},change={},more=[]) {
    const actions={
      listWorkflowRuns: async options=>{
        assert.equal(options.workflow_id,'sdk-registry-check.yml')
        assert.equal(options.head_sha,version)
        return {data:{workflow_runs:[{...pre,...run},...more]}}
      },
      getWorkflowRun: async()=>({data:{created_at:'2026-01-01T00:01:00Z'}}),
      listJobsForWorkflowRun: async()=>({data:{total_count:1,jobs:[{...job,...change}]}})
    }
    return proof({github:{rest:{actions}},context})
  }
  assert.equal(await simulate(),first)
  assert.equal(await simulate({display_title:'Axiom npm preflight / none'}),'')
  for (const change of [{id:45},{head_sha:other},{repository:{id:1}},{head_repository:{id:1}},
    {event:'pull_request'},{run_attempt:2},{head_branch:'dev'},{status:'queued'},{conclusion:'failure'},
    {actor:{login:'other'}},{triggering_actor:{login:'other'}},{display_title:'Axiom npm preflight / *'},
    {updated_at:'2026-01-01T00:02:00Z'}]) await assert.rejects(simulate(change))
  for (const change of [{runner_id:0},{run_attempt:2},{run_id:1},{head_sha:other},{steps:[]},
    {conclusion:'skipped'}]) await assert.rejects(simulate({},change))
  await assert.rejects(simulate({},{},[{...pre,id:43,conclusion:'failure'}]))
})

test('one formal regression must bind the current tag, main tip, run and attempt',async()=>{
  const execution=read('sdk-execute')
  assert.equal(execution.split('uses: ./.github/workflows/main-regression.yml').length-1,1)
  assert.match(execution,/main-regression\.yml\n +with:\n +hosted: .*github.event_name == 'push'/)
  const proof = execution.split('  regression-proof:\n')[1].split('          script: |\n')[1].split('\n  release-conformance:')[0]
  const run = new (Object.getPrototypeOf(async function(){}).constructor)('github','context','process',proof)
  const context = {repo,runId:43,sha:version,ref:tag}
  const expected = [43,1,version,tag].join(':')
  function simulate(change={}, stale='') {
    const repos={getCommit:async ({ref})=>({data:{sha:ref===stale?other:version}})}
    return run({rest:{repos}},context,{env:{FORMAL:'true',RESULT:'success',PROOF:expected,GITHUB_RUN_ATTEMPT:'1',...change}})
  }
  await simulate()
  for (const change of [{GITHUB_RUN_ATTEMPT:'2'},{RESULT:'skipped'},{RESULT:'failure'},{PROOF:''},
    ...['43','1',version,tag].map(part=>({PROOF:expected.replace(part,'x')}))]) await assert.rejects(simulate(change))
  for (const ref of [tag,'refs/heads/main']) await assert.rejects(simulate({},ref))
  await simulate({FORMAL:'false',RESULT:'skipped',PROOF:''})
})

test('signed registry reader accepts only exact missing versions over one authenticated TLS request',async()=>{
  const reader=fs.readFileSync(path.resolve(__dirname,'../registry_reader.cjs'),'utf8')
  const endpoint='/@mostorm%2faxiom/2.10.12'
  const absent="this version doesn't exist: 2.10.12"
  async function simulate(statusCode,body,redirect=false){
    let output=''
    const process={argv:['node','reader','/fixture/npm-cli.js',endpoint],stdout:{write:s=>{output+=s}}}
    let requests=0
    class Agent { addRequest(){requests++} }
    const modules={
      '@npmcli/config':class { async load(){} },
      '@npmcli/config/lib/definitions':{},
      'npm-registry-fetch':async(url,opts)=>{
        assert.equal(url,'https://npm.nearhub.cc'+endpoint)
        assert.equal(opts.strictSSL,true)
        const request={path:endpoint,method:'GET'},server={host:'npm.nearhub.cc',port:443}
        opts.agent.addRequest(request,server)
        if(redirect) opts.agent.addRequest(request,server)
        throw {statusCode,body}
      }
    }
    const mocks={'node:https':{Agent},'node:module':{createRequire:()=>name=>modules[name]},'node:path':path}
    await require('node:vm').runInNewContext(reader,{require:name=>mocks[name],process})
    assert.equal(requests,1)
    if(process.exitCode){
      assert.equal(output,'')
      return null
    }
    return JSON.parse(output)
  }
  assert.deepEqual(await simulate(404,{error:absent}),[404,{error:absent}])
  for(const code of [301,302,401,403,500]) assert.equal(await simulate(code,{error:absent}),null)
  for(const body of [{error:'version not found'},{error:'not found'},{error:absent+'0'},
    {error:absent,name:'other'},{error:absent,version:'2.10.12'}]) assert.equal(await simulate(404,body),null)
  assert.equal(await simulate(404,{error:absent},true),null)
})

test('Web upload allows exactly one TLS PUT of the verified archive through npm',async()=>{
  const {createHash} = require('node:crypto')
  const source=fs.readFileSync(path.resolve(__dirname,'../web_put.cjs'),'utf8')
  const body=Buffer.from('isolated Web fixture')
  const integrity='sha512-'+createHash('sha512').update(body).digest('base64')
  const manifest={name:'@mostorm/axiom',version:'2.10.12',private:false,publishConfig:{access:'restricted',tag:'latest'}}
  const sent=[]
  const server={host:'npm.nearhub.cc',port:443}
  const web={method:'PUT',path:'/@mostorm%2faxiom'}
  const process={env:{NODE_AUTH_TOKEN:'fixture'}}
  const npm=name=>{
    if (name==='../package.json') return {version:'fixture'}
    assert.equal(name,'libnpmpublish')
    return {publish:async(pkg,bytes,options)=>{
      assert.deepEqual(pkg,manifest)
      assert.deepEqual(bytes,body)
      assert.equal(options.registry,'https://npm.nearhub.cc/')
      assert.equal(options['@mostorm:registry'],options.registry)
      assert.equal(options.access,'restricted')
      assert.equal(options.defaultTag,'latest')
      assert.equal(options.retry.retries,0)
      assert.equal(options.strictSSL,true)
      const {agent}=options
      for(const change of [{host:'other.invalid'},{port:80},{rejectUnauthorized:false}])
        assert.throws(()=>agent.addRequest(web,{...server,...change}))
      for(const change of [{method:'GET'},{path:'/@mostorm%2faxiom-mcp'}])
        assert.throws(()=>agent.addRequest({...web,...change},server))
      agent.addRequest(web,server)
      assert.throws(()=>agent.addRequest(web,server))
      return {status:201}
    }}
  }
  const fixture=name=>({
    'node:module':{createRequire:()=>npm},
    'node:crypto':{createHash},
    'node:https':{Agent:class {addRequest(){sent.push(true)}}},
    'node:fs':{readFileSync:p=>p==='source/package.json'?JSON.stringify(manifest):body}
  })[name]
  const upload=new Function('require','process','module',source+'\nreturn upload')(fixture,process,{exports:{}})
  const run=(sri=integrity)=>upload('cli','archive',sri,'2.10.12')
  await assert.rejects(run('wrong'))
  await assert.rejects(upload('cli','archive',integrity,'2.10.2'))
  // libnpmpublish gives a manifest-level tag priority over defaultTag.
  manifest.tag='web-preview'
  await assert.rejects(run())
  delete manifest.tag
  assert.equal(sent.length,0)
  await run()
  assert.equal(sent.length,1)
})

test('protected Web dispatch exposes only repository npm access in the final approved step',()=>{
  const caller = read('sdk-preview-release').split('\n  web-only:\n')[1]
  assert.deepEqual(bindings('sdk-preview-release','web-only',['AXIOM_NPM_TOKEN']),
    {AXIOM_NPM_TOKEN:'${{ secrets.AXIOM_NPM_TOKEN }}'})
  assert.match(caller,/uses: Mostorm-Labs\/axiom\/\.github\/workflows\/web-only.yml@main/)
  const condition = caller.split('if: >-')[1].split('permissions:')[0].trim()
  const allowed = new Function('github','inputs','return (' + condition + ')')
  const event = {event_name:'workflow_dispatch',repository_id:'1306396623',repository:'Mostorm-Labs/axiom',
    ref:'refs/heads/web-release/2.12.0',ref_protected:true,actor:'luckievan',triggering_actor:'luckievan',
    run_attempt:1,sha:version}
  const args = {web_only:'evidence',reviewed_sha:version,web_preview:'off'}
  assert.ok(allowed(event,args))
  for (const change of [{event_name:'pull_request'},{ref:'refs/heads/main'},{ref_protected:false},
    {actor:'other'},{triggering_actor:'other'},{run_attempt:2},{sha:other}])
    assert.ok(!allowed({...event,...change},args))
  for (const change of [{web_only:''},{web_preview:'publish'},{publish_release:true},{protocol_publish:true}])
    assert.ok(!allowed(event,{...args,...change}))
  const route = read('web-only')
  assert.match(route,/workflow_call:\n    secrets:\n      AXIOM_NPM_TOKEN:\n        required: true/)
  assert.equal((route.match(/secrets\.|NODE_AUTH_TOKEN/g)||[]).length,2)
  assert.match(route,/environment: axiom-web-release-2120[\s\S]*web_only prepare[\s\S]*web_2120\.py approved\n      - name: [^\n]+\n        env:\n          VERIFIED_WEB_RECEIPT: \$\{\{ steps\.verify\.outputs\.receipt \}\}\n          NODE_AUTH_TOKEN: \$\{\{ secrets\.AXIOM_NPM_TOKEN \}\}\n        run: python -B -m tools.release.web_only publish\s*$/)
})

test('single preview is exclusive to the reviewed protected branch',()=>{
  const wrapper=read('sdk-preview-release')
  const gate=wrapper.split('\n  preview-source:\n')[1].split('if: >-')[1].split('permissions:')[0]
  const allowed=new Function('github','inputs','return ('+gate+')')
  const event={event_name:'workflow_dispatch',repository_id:'1306396623',repository:'Mostorm-Labs/axiom',
    ref:'refs/heads/web-release/2.12.0',ref_protected:true,actor:'luckievan',triggering_actor:'luckievan',
    run_attempt:1,sha:version}
  const args={web_preview:'single',reviewed_sha:version}
  assert.ok(allowed(event,args))
  for(const change of [{ref_protected:false},{ref:'refs/heads/main'},{actor:'other'},{run_attempt:2},{sha:other}])
    assert.ok(!allowed({...event,...change},args))
  for(const key of ['web_only','web_formal','protocol_validate','protocol_publish','protocol_source_run',
    'protocol_source_revision','publish_release','browser_probe_only','web_preview'])
    assert.ok(!allowed(event,{...args,[key]:'conflict'}))
  assert.deepEqual(bindings('sdk-preview-release','single-preview',['AXIOM_NPM_TOKEN']),
    {AXIOM_NPM_TOKEN:'${{ secrets.AXIOM_NPM_TOKEN }}'})
})

test('formal Web is manual, exclusive, current-main and token isolated',()=>{
  const wrapper=read('sdk-preview-release')
  const body=wrapper.split('\n  formal-web:\n')[1]
  const request=wrapper.split('\n  formal-web-request:\n')[1].split('\n  formal-web:\n')[0]
  assert.match(request,/github.event_name == 'workflow_dispatch' && inputs.web_formal/)
  assert.match(request,/run: exit 1/)
  assert.match(body,/needs: formal-web-request/)
  const gate=body.split('if: >-')[1].split('permissions:')[0]
  const allowed=new Function('github','inputs','return ('+gate+')')
  const event={event_name:'workflow_dispatch',repository_id:'1306396623',repository:'Mostorm-Labs/axiom',
    ref:'refs/heads/main',ref_protected:true,workflow_sha:version,sha:version,
    actor:'luckievan',triggering_actor:'luckievan',run_attempt:1}
  const inputs={web_formal:true,reviewed_sha:version,web_preview:'off'}
  assert.ok(allowed(event,inputs))
  for(const change of [{event_name:'push'},{ref:'refs/tags/v3.1.0'},{ref_protected:false},
    {workflow_sha:other},{actor:'other'},{triggering_actor:'other'},{run_attempt:2}])
    assert.ok(!allowed({...event,...change},inputs))
  for(const change of [{web_formal:false},{reviewed_sha:other},{web_only:'proof'},
    {web_preview:'publish'},{publish_release:true},{protocol_publish:true},{browser_probe_only:true}])
    assert.ok(!allowed(event,{...inputs,...change}))
  assert.deepEqual(bindings('sdk-preview-release','formal-web',['AXIOM_NPM_TOKEN','WECOM_ROBOTS_KEY']),
    {AXIOM_NPM_TOKEN:'${{ secrets.AXIOM_NPM_TOKEN }}', WECOM_ROBOTS_KEY:'${{ secrets.WECOM_ROBOTS_KEY }}'})
  const sdk=wrapper.split('\n  sdk:\n')[1].split('\n  publish-auto:')[0]
  assert.match(sdk,/!inputs\.web_formal/)
  const workflow=read('web-formal')
  assert.doesNotMatch(workflow,/^  (push|workflow_dispatch):/m)
  assert.match(workflow,/group: axiom-formal-publication/)
  assert.match(workflow,/environment: axiom-release-publish/)
  assert.doesNotMatch(workflow,/g0-conformance\.yml|windows-|macos-/)
  assert.match(workflow,/--adapter web/)
  assert.equal((workflow.match(/secrets\.AXIOM_NPM_TOKEN/g)||[]).length,1)
  assert.ok(workflow.indexOf('web_formal prepare') < workflow.indexOf('secrets.AXIOM_NPM_TOKEN'))
  assert.equal((workflow.match(/secrets\.WECOM_ROBOTS_KEY/g)||[]).length,1)
  assert.match(workflow,/needs: web[\s\S]*needs\.web\.result == 'success'[\s\S]*environment: axiom-release-notify/)
  assert.doesNotMatch(workflow,/secrets\.AXIOM_RELEASE_IDENTITY|publish-protocol|publish-mcp/)
})
