const fs = require('node:fs')
const path = require('node:path')
const test = require('node:test')
const assert = require('node:assert/strict')
const read = file => fs.readFileSync(path.resolve(__dirname, '../../../.github/workflows', file + '.yml'), 'utf8')
const source = read('release-source').split('          script: |\n')[1]
const check = new (Object.getPrototypeOf(async function(){}).constructor)('github','context','process',source)
const version = 'a'.repeat(40), other = 'b'.repeat(40)
const tag = 'refs/tags/v2.10.1'
const repo = {owner:'Mostorm-Labs',repo:'axiom'}
const sdk = '.github/workflows/sdk-preview-release.yml', rn = '.github/workflows/rn-sdk-release.yml'
const repository = {id:1306396623}
const trusted = {login:'luckievan'}
const base = {repository,head_repository:repository,run_attempt:1,head_sha:version,actor:trusted,
  triggering_actor:trusted,path:sdk,event:'push',run_number:37,status:'in_progress',head_branch:'v2.10.1'}
function simulate({entry='sdk',event='workflow_dispatch',ref=tag,actor='luckievan',revision=version,
  main=version,resolved=version,wrapper='trusted',run={},parent={},env={},payload={}}={}) {
  const file = entry==='sdk'?sdk:rn
  const github = {rest:{actions:{getWorkflowRun:async ({run_id})=>({data:run_id===42?
    {...base,actor:{login:actor},triggering_actor:{login:actor},event,path:file,...run}:{...base,...parent}})},
    repos:{getCommit:async x=>({data:{sha:x.ref==='refs/heads/main'?main:resolved}}),
      getContent:async x=>({data:{sha:x.ref===main?'trusted':wrapper}})}}}
  return check(github,{repo,runId:42,sha:version,actor,eventName:event,ref,payload},
    {env:{ENTRY:entry,REVISION:revision,OPERATOR:'luckievan',GITHUB_RUN_ATTEMPT:'1',
      CONTROL_SHA:main,CONTROL_REF:'Mostorm-Labs/axiom/.github/workflows/release-source.yml@refs/heads/main',
      GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/'+file+'@'+ref,...env}})
}
test('tag push and manual selection preserve caller SHA, including standalone RN',async()=>{
  await simulate({event:'push',revision:''})
  await simulate({ref:'refs/heads/main',revision:''})
  await simulate({main:other})
  await simulate({entry:'rn',main:other})
  await simulate({entry:'rn',revision:'main',ref:'refs/heads/main'})
})
test('reject wrong wrapper, changed tag, stale input, fork, spoof and duplicate attempts',async()=>{
  for(const input of [{main:other,wrapper:'tampered'},{resolved:other},{event:'push',main:other},
    {event:'push',payload:{deleted:true}},{event:'push',payload:{forced:true}},{event:'pull_request'},
    {entry:'rn',payload:{inputs:{role:'owner'}}},{actor:'other'},{revision:other},{run:{head_repository:{id:99}}},{run:{path:rn}},
    {run:{head_sha:other}},{run:{run_attempt:2}},{env:{GITHUB_RUN_ATTEMPT:'2'}},
    {env:{CONTROL_SHA:other}},{env:{CONTROL_REF:'refs/tags/v2.10.1'}},{env:{GITHUB_WORKFLOW_REF:'foreign'}},{ref:'refs/tags/not-a-version'}])
    await assert.rejects(simulate(input))
})
test('bot dispatch requires exact matching parent before runner selection',async()=>{
  const child={entry:'rn',actor:'github-actions[bot]',payload:{inputs:{tag:version,parent:'9',role:'owner',build:'37'}}}
  await simulate(child)
  for(const parent of [{path:rn},{run_number:38},{status:'completed'},{head_sha:other},{head_branch:'main'}])
    await assert.rejects(simulate({...child,parent}))
})
test('only main workers own local jobs, outer workflows keep stable run identity',()=>{
  for(const [name,kind] of [['sdk-preview-release','sdk'],['rn-sdk-release','rn']]){
    const wrapper=read(name), body=read(kind+'-execute')
    assert.ok(wrapper.includes('uses: Mostorm-Labs/axiom/.github/workflows/'+kind+'-execute.yml@main'))
    assert.doesNotMatch(wrapper,/runs-on:|secrets: inherit/)
    assert.match(body,/  workflow_call:/)
    assert.doesNotMatch(body,/^  (push|workflow_dispatch):/m)
    assert.match(body,/uses: .\/.github\/workflows\/release-source.yml/)
    assert.match(body,/ref: \$\{\{ github.sha \}\}/)
  }
  const sdkBody=read('sdk-execute')
  assert.match(sdkBody,/uses: .\/.github\/workflows\/rn-execute.yml/)
  assert.match(sdkBody,/cleanup-delivery:[\s\S]*always\(\)[\s\S]*runs-on: \*handoff-host/)
  assert.equal((sdkBody.match(/check_release_ref\n +gh release/g)||[]).length,3)
})

test('immutable delivery stops on draft, tag drift and failed upload without replay',()=>{
  const {spawnSync}=require('node:child_process')
  const write=read('sdk-execute').split('          check_release_ref() {')[1].split('\n      - name:')[0]
  const fixture=`
    set -euo pipefail
    gh() {
      if [[ "$1" == release ]]; then
        echo "$2"
        if [[ "$2" == upload && "$MODE" == fail ]]; then return 1; fi
      elif [[ "$2" == --paginate ]]; then
        if [[ "$MODE" == duplicate ]]; then echo v2.10.1; else echo v2.10.0; fi
      elif [[ "$MODE" == drift ]]; then echo other
      else echo commit
      fi
    }
    display_version=test
    check_release_ref() {${write}`
  for(const [mode,expected] of [['ok','create upload edit'],['fail','create upload'],['duplicate',''],['drift','']]){
    const result=spawnSync('/bin/bash',['-c',fixture],{encoding:'utf8',env:{
      GITHUB_REPOSITORY:'example/test',GITHUB_REF:tag,GITHUB_SHA:'commit',GITHUB_REF_NAME:'v2.10.1',MODE:mode}})
    assert.equal(result.status===0,mode==='ok',result.stderr)
    assert.equal(result.stdout.trim().split('\n').join(' '),expected)
  }
})
