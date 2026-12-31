const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const yaml=fs.readFileSync(require.resolve('../workflows/sdk-execute.yml'),'utf8')
const code=yaml.split('      - name: Require live main and tag before checkout\n')[1]
  .split('          script: |\n')[1].split('\n      - name: Checkout trusted producer admission control')[0]
const AsyncFunction=Object.getPrototypeOf(async function(){}).constructor
const execute=new AsyncFunction('github','context','setTimeout','process',code)
const sha='a'.repeat(40), context={repo:{owner:'Mostorm-Labs',repo:'axiom'},runId:42,sha,ref:'refs/tags/v3.1.0'}
const correct={id:77,name:'sdk / Build and verify windows',status:'in_progress',run_id:42,run_attempt:1,
  runner_id:464,runner_name:'windows-ci-01',runner_group_name:'windows-build-signing',head_sha:sha,
  labels:['self-hosted','Windows','X64','build','windows-ci-01']}
async function check(jobs, changeTotal=false, drift=false, attempt='1') {
  const github={request:async(_route,args)=>({data:{total_count:jobs.length+(changeTotal && args.page===2?1:0),
    jobs:jobs.slice((args.page-1)*100,args.page*100)}}),
    rest:{repos:{getCommit:async()=>({data:{sha:drift?'b'.repeat(40):sha}})}}}
  return execute(github,context,fn=>fn(),{env:{GITHUB_RUN_ATTEMPT:attempt}})
}
test('assignment is bound to the exact runner even after the first jobs page',async()=>{
  const jobs=Array.from({length:100},(_,i)=>({id:i+100,status:'completed',name:'other'})).concat(correct)
  await check(jobs)
  await check([{...correct,run_attempt:2}],false,false,'2')
  await assert.rejects(check([correct],false,false,'2'))
})
test('wrong runner, labels, source or incomplete results fail closed',async()=>{
  for (const change of [{runner_id:465},{runner_name:'other'},{head_sha:'b'.repeat(40)},
    {run_attempt:2},{labels:['self-hosted']},{runner_group_name:'other'}])
    await assert.rejects(check([{...correct,...change}]))
  await assert.rejects(check([correct,{...correct,id:78}]))
  await assert.rejects(check([correct],false,true))
  const many=Array.from({length:100},(_,i)=>({id:i+100,status:'completed',name:'other'})).concat(correct)
  await assert.rejects(check(many,true),/Incomplete/)
})
