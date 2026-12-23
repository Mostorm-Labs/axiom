// Opt-in local benchmark. AXIOM_LOCAL_SCENE is read only; scene data is never printed.
// Each case uses a fresh real native Session and the same DataPort settings.
import {readFile} from 'node:fs/promises';
import {spawn, execFileSync} from 'node:child_process';
import {createInterface} from 'node:readline';
import os from 'node:os';
import {createTransportController} from '../../sdk/api/internal/transport.mjs';

const host=process.argv[2];
if(!host) throw Error('Usage: node scene_atomic_benchmark.mjs <native-transport-host>');
const repeats=Number(process.env.AXIOM_BENCH_REPEATS||3);
if(!Number.isInteger(repeats)||repeats<1||repeats>30)throw Error('invalid repeats');
const synthetic=count=>({version:1,objects:Array.from({length:count},(_,i)=>({
  id:(i+1).toString(16).padStart(32,'0'),kind:'shape',shape:'rectangle',
  transform:[1,0,0,1,(i%100)*12,Math.floor(i/100)*12],width:10,height:10,
  style:{fill:[.25,.5,.75,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:1,opacity:1},
}))});
const cases=[['synthetic-325',synthetic(325)],['synthetic-4096',synthetic(4096)]];
if(process.env.AXIOM_LOCAL_SCENE) {
  const local=JSON.parse(await readFile(process.env.AXIOM_LOCAL_SCENE,'utf8'));
  cases.unshift(['local-shapes',{version:1,objects:local.objects.filter(o=>o.kind==='shape')}]);
}
const selected=process.env.AXIOM_BENCH_CASES?.split(',');
if(selected && selected.some(name=>!cases.some(([candidate])=>candidate===name)))throw Error('unknown benchmark case');
const rss=pid=>{
  try {return Number(execFileSync('ps',['-o','rss=','-p',String(pid)],{encoding:'utf8'}).trim())*1024;}
  catch {return null;}
};
async function run(scene,mode) {
  const child=spawn(host,[],{stdio:['pipe','pipe','ignore']});
  const lines=createInterface({input:child.stdout}), waiting=[];
  lines.on('line',line=>waiting.shift()?.(JSON.parse(line)));
  const raw=(command,args={})=>new Promise((resolve,reject)=>{
    waiting.push(resolve);child.stdin.write(JSON.stringify({request:{command,...args},bytes:[]})+'\n',e=>e&&reject(e));
  });
  try {
    if(!(await raw('open',{documentId:'19300000000000000000000000000005',builtinFonts:false})).ok)throw Error('open');
    const sdk=createTransportController({owner:'bench',version:'local',request:raw,subscribe(){return()=>{};},close:()=>raw('close')});
    await sdk.multi.setPermission('localSingleUser');
    await sdk.data.attach({capacity:4096,byteCapacity:134217728});
    const basis=await sdk.readSceneBasis();
    const startHost=rss(child.pid),startJS=process.memoryUsage().rss;
    let peakHost=startHost,peakJS=startJS;
    const timer=setInterval(()=>{const current=rss(child.pid);if(current!==null)peakHost=Math.max(peakHost??0,current);peakJS=Math.max(peakJS,process.memoryUsage().rss);},25);
    const start=performance.now();
    let result;
    try {result=await (mode==='atomic'?sdk.importSceneJsonAtomic(scene,{basis}):sdk.importSceneJson(scene,{basis}));}
    finally {clearInterval(timer);}
    const elapsedMs=performance.now()-start;
    const endHost=rss(child.pid);if(endHost!==null)peakHost=Math.max(peakHost??0,endHost);
    peakJS=Math.max(peakJS,process.memoryUsage().rss);
    const status=await sdk.data.status();
    if(result.status!=='applied'||result.results.length!==scene.objects.length)throw Error(`unexpected ${mode} outcome ${result.status}`);
    return {elapsedMs,hostRssStart:startHost,hostRssPeakSampled:peakHost,jsRssStart:startJS,jsRssPeakSampled:peakJS,
      packets:status.pending,packetBytes:status.pendingBytes,generation:result.generation};
  } finally {child.stdin.end();await new Promise(r=>child.once('exit',r));}
}
const output={method:'fresh native Session, DataPort 4096 packets / 128 MiB; RSS sampled every 25 ms including end, not high-water',
  arch:os.arch(),platform:os.platform(),release:os.release(),node:process.version,repeats,cases:[]};
for(const [name,scene] of cases.filter(([name])=>!selected || selected.includes(name))){
  // Separate warmup, then alternate order to reduce systematic ordering bias.
  await run(scene,'atomic');await run(scene,'legacy');
  const samples={atomic:[],legacy:[]};
  for(let i=0;i<repeats;i++)for(const mode of i%2?['legacy','atomic']:['atomic','legacy'])samples[mode].push(await run(scene,mode));
  output.cases.push({name,count:scene.objects.length,samples});
  console.error(`Completed ${name}`);
}
console.log(JSON.stringify(output,null,2));
