const test=require('node:test')
const assert=require('node:assert/strict')
const yaml=require('node:fs').readFileSync(require.resolve('../workflows/rn-execute.yml'),'utf8')
const body=yaml.split('with: &mac-assignment\n')[1].split('          script: |\n')[1].split('\n      - ')[0]
const AsyncFunction=Object.getPrototypeOf(async function(){}).constructor
const verify=new AsyncFunction('github','context','core','process','setTimeout',body)
const sha='a'.repeat(40), ref='refs/tags/v3.1.0'
const context={repo:{owner:'Mostorm-Labs',repo:'axiom'},runId:42,sha,ref,actor:'luckievan',eventName:'push'}
const env={GITHUB_WORKFLOW_REF:'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+ref,
  GITHUB_REPOSITORY:'Mostorm-Labs/axiom',GITHUB_REPOSITORY_ID:'1306396623',GITHUB_RUN_ATTEMPT:'1',
  GITHUB_REF_NAME:'v3.1.0',GITHUB_REF_PROTECTED:'true',GITHUB_WORKFLOW_SHA:sha,CONTROL_SHA:sha,
  MAC_JOB:'native-sdk / native (apple)',MAC_SCOPE:'03',RUNNER_NAME:'mac-ci-arm64-03-Gin',
  RUNNER_ENVIRONMENT:'self-hosted',RUNNER_OS:'macOS',RUNNER_ARCH:'ARM64'}
const apple={id:5,name:'sdk / native-sdk / native (apple)',status:'in_progress',run_id:42,run_attempt:1,
  head_sha:sha,head_branch:'v3.1.0',runner_id:666,runner_name:'mac-ci-arm64-03-Gin',runner_group_id:1,
  runner_group_name:'Default',labels:['self-hosted','macOS','ARM64','mac-ci-arm64-03']}
async function run(jobs) {
  const out={}
  const github={rest:{repos:{getCommit:async()=>({data:{sha,commit:{tree:{sha:'b'.repeat(40)}}}})}},
    request:async(_route,args)=>({data:{total_count:jobs.length,jobs:jobs.slice((args.page-1)*100,args.page*100)}})}
  await verify(github,context,{info(){},exportVariable:(key,value)=>out[key]=value},{env},fn=>fn())
  return out
}
test('03 assignment is found after the first page',async()=>{
  const jobs=Array.from({length:100},(_,i)=>({id:100+i,name:'other'})).concat(apple)
  assert.equal((await run(jobs)).AXIOM_RELEASE_MAC_ID,'666')
})
test('wrong or ambiguous runner never passes',async()=>{
  await assert.rejects(run([{...apple,runner_id:490}]))
  await assert.rejects(run([{...apple,labels:['self-hosted']}]))
  await assert.rejects(run([apple,{...apple,id:6}]))
})
