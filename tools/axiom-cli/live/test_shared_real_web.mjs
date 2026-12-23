// Packaged native shared owner + two real Web SDK boards, loopback only.
import assert from 'node:assert/strict';
import {spawn, execFileSync} from 'node:child_process';
import {randomBytes, createHash} from 'node:crypto';
import {createInterface} from 'node:readline';
import {access, mkdtemp, readFile, realpath, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {withBrowser} from '../../../verification/mcp-p0-e2e/browser-harness.mjs';

const sdk=process.env.AXIOM_P0_WEB_SDK, agent=process.env.AXIOM_P0_AGENT_PATH, requestedBinary=process.env.AXIOM_NATIVE_BINARY;
if (!sdk || !agent || !requestedBinary || !path.isAbsolute(sdk) || !path.isAbsolute(agent) || !path.isAbsolute(requestedBinary))
  throw Error('Set absolute AXIOM_P0_WEB_SDK, AXIOM_P0_AGENT_PATH and AXIOM_NATIVE_BINARY');
const binary=await realpath(requestedBinary);
const html=`<!doctype html><meta charset="utf-8"><div id="a" style="width:400px;height:300px"></div><div id="b" style="width:400px;height:300px"></div><script type="module">
import {createRuntime} from '/sdk/axiom.mjs'; import {createLiveAgent} from '/agent.mjs';
class NamedSocket extends WebSocket {send(data){const m=JSON.parse(data);if(m.method==='session.register'){m.params.sessionName='同名';m.params.canvasName='同名';}super.send(JSON.stringify(m));}}
try {
 const boards={};
 for(const [name,doc] of [['a','19700000000000000000000000000001'],['b','19700000000000000000000000000002']]) {
  const runtime=await createRuntime({mount:document.getElementById(name),documentId:doc,permission:'localSingleUser'});
  let gate,release,arrived=false,completed=0;
  const controller={exportSceneJson:()=>runtime.exportSceneJson(),importSceneJson:(...args)=>runtime.importSceneJson(...args),exportImage:(...args)=>runtime.exportImage(...args),readBuildInfo:()=>runtime.readBuildInfo(),applyScenePatchAtomic:(...args)=>runtime.applyScenePatchAtomic(...args),
   async applyScenePatch(...args){if(gate){arrived=true;await gate;gate=undefined;}try{return await runtime.applyScenePatch(...args);}finally{completed++;}}};
  const agent=createLiveAgent({controller,sessionId:'same-session',canvasId:name,WebSocket:NamedSocket,reconnectDelay:100});
  boards[name]={agent,runtime,arm:()=>{arrived=false;gate=new Promise(r=>release=r);},arrived:()=>arrived,release:()=>release(),completed:()=>completed};
 }
 window.p0={start:(n,url,token)=>boards[n].agent.start({url,token}),stop:n=>boards[n].agent.stop(),target:n=>boards[n].agent.target,state:n=>boards[n].agent.state,
  inspect:n=>boards[n].runtime.exportSceneJson(),build:n=>boards[n].runtime.readBuildInfo(),arm:n=>boards[n].arm(),arrived:n=>boards[n].arrived(),release:n=>boards[n].release(),completed:n=>boards[n].completed()};
}catch(e){window.p0error=String(e?.stack||e);}
</script>`;
const shape=id=>({id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}});
const change=(before,dx)=>({action:'update',before,after:{...before,transform:[...before.transform.slice(0,4),before.transform[4]+dx,before.transform[5]]}});
const delay=ms=>new Promise(r=>setTimeout(r,ms));
async function waitFor(evaluate,expression) {for(let i=0;i<300;i++){const v=await evaluate(expression);if(v)return v;await delay(50);}throw Error(`Timed out: ${expression}`);}
async function exitWithin(child,timeout=6000) {
  if(child.exitCode!==null || child.signalCode!==null)return;
  let timer;await Promise.race([new Promise(resolve=>child.once('exit',resolve)),new Promise((_,reject)=>{timer=setTimeout(()=>reject(Error('child did not exit')),timeout);})]).finally(()=>clearTimeout(timer));
}
function monitor(child) {
  const lines=[];let wake,ended=false;
  createInterface({input:child.stdout}).on('line',line=>{try{lines.push(JSON.parse(line));}catch{lines.push({type:'invalid-output'});}if(wake){wake();wake=undefined;}});
  child.once('exit',()=>{ended=true;if(wake){wake();wake=undefined;}});
  return async function next() {
    for(;;){if(lines.length)return lines.shift();if(ended)throw Error('supervisor exited');
      let timer;await Promise.race([new Promise(resolve=>{wake=resolve;}),new Promise((_,reject)=>{timer=setTimeout(()=>reject(Error('supervisor timed out')),12000);})]).finally(()=>clearTimeout(timer));}
  };
}
class Client {
  constructor(dir,token) {
    this.process=spawn(binary,['mcp','--shared-proxy','--shared-directory',dir],{env:{...process.env,AXIOM_SHARED_TOKEN:token},stdio:['pipe','pipe','pipe']});
    this.pending=new Map();this.id=0;this.stderr='';
    this.process.stderr.on('data',b=>{if(this.stderr.length<8192)this.stderr+=b.toString();});
    createInterface({input:this.process.stdout}).on('line',line=>{let msg;try{msg=JSON.parse(line);}catch{return;}const p=this.pending.get(msg.id);if(p){this.pending.delete(msg.id);msg.error?p.reject(Error('MCP error')):p.resolve(msg.result);}});
    this.process.once('exit',()=>{for(const p of this.pending.values())p.reject(Error('proxy exited'));this.pending.clear();});
  }
  rpc(method,params={}) {
    const id=++this.id;
    return new Promise((resolve,reject)=>{
      const timer=setTimeout(()=>{this.pending.delete(id);reject(Error('MCP request timed out'));},12000);
      this.pending.set(id,{resolve:v=>{clearTimeout(timer);resolve(v);},reject:e=>{clearTimeout(timer);reject(e);}});
      this.process.stdin.write(JSON.stringify({jsonrpc:'2.0',id,method,params})+'\n');
    });
  }
  async initialize(){await this.rpc('initialize',{protocolVersion:'2025-06-18',capabilities:{},clientInfo:{name:'shared-real-web',version:'1'}});this.process.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n');}
  call(name,args={}){return this.rpc('tools/call',{name,arguments:args});}
  async close(){this.process.stdin.end();await exitWithin(this.process);assert.equal(this.process.exitCode,0);}
}
const value=r=>{assert.notEqual(r?.isError,true,JSON.stringify(r));return JSON.parse(r.content.find(c=>c.type==='text').text);};
const error=(r,code)=>{assert.equal(r?.isError,true,JSON.stringify(r));assert.ok(r.content[0].text.includes(code),JSON.stringify(r));};
const send=(child,message)=>child.stdin.write(JSON.stringify(message)+'\n');
function ownerCommand(pid,supervisorPid) {
  const ppid=Number(execFileSync('ps',['-p',String(pid),'-o','ppid='],{encoding:'utf8'}).trim());
  const command=execFileSync('ps',['-p',String(pid),'-o','command='],{encoding:'utf8'}).trim();
  assert.equal(ppid,supervisorPid);assert.ok(command.startsWith(binary+' '));return command;
}
function gone(pid){try{process.kill(pid,0);return false;}catch(e){if(e.code==='ESRCH')return true;throw e;}}
function isOurOwner(pid,directory){
  try {const command=execFileSync('ps',['-p',String(pid),'-o','command='],{encoding:'utf8'}).trim();
    return command.startsWith(binary+' ') && command.includes('--shared-owner') && command.includes(`--shared-directory ${directory} `);
  } catch {return false;}
}
const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-shared-web-')));
try {
await withBrowser({sdk,agent,html},async({origin,evaluate,browserVersion})=>{
 const liveToken=randomBytes(32).toString('hex'), tokens=[randomBytes(32).toString('hex'),randomBytes(32).toString('hex')];
 const board=(canvasId)=>({sessionId:'same-session',canvasId,read:true,write:true,revoke:false});
 const grants=[{token:tokens[0],targets:[board('a')]},{token:tokens[1],targets:[board('a'),board('b')]}];
 const args=['mcp','--shared-supervisor','--shared-directory',directory,'--live-port','0','--live-origin',origin];
 const env={...process.env,AXIOM_LIVE_TOKEN:liveToken,AXIOM_SHARED_GRANTS:JSON.stringify(grants)};
 const launch=()=>spawn(binary,args,{env,stdio:['pipe','pipe','pipe']});
 const supervisor=launch(), next=monitor(supervisor), clients=[], owners=[];let rival,orphanSupervisor;
 supervisor.stderr.on('data',()=>{});
 try {
  let ready=await next();assert.equal(ready.type,'ready');assert.equal(ready.restarted,false);
  const first=ready.pid;owners.push(first);let command=ownerCommand(first,supervisor.pid);
  for(const secret of [liveToken,...tokens])assert.ok(!command.includes(secret));
  rival=launch();rival.stderr.on('data',()=>{});const rivalNext=monitor(rival);assert.equal((await rivalNext()).type,'restarting');send(rival,{type:'shutdown'});
  assert.equal((await rivalNext()).type,'stopped');await exitWithin(rival);assert.equal(rival.exitCode,0);rival=undefined;
  let url=`ws://127.0.0.1:${ready.port}/`;
  await evaluate(`window.p0.start('a',${JSON.stringify(url)},${JSON.stringify(liveToken)});window.p0.start('b',${JSON.stringify(url)},${JSON.stringify(liveToken)})`);
  const oldA=await waitFor(evaluate,"window.p0.target('a')"),oldB=await waitFor(evaluate,"window.p0.target('b')");assert.notDeepEqual(oldA,oldB);
  const a=new Client(directory,tokens[0]),b=new Client(directory,tokens[1]);clients.push(a,b);await Promise.all([a.initialize(),b.initialize()]);
  assert.deepEqual(value(await a.call('live_targets')),[oldA]);
  const all=value(await b.call('live_targets'));assert.equal(all.length,2);assert.ok(all.some(t=>t.canvasId==='a')&&all.some(t=>t.canvasId==='b'));
  error(await a.call('live_read',{target:oldB}),'LIVE_TARGET_UNAVAILABLE');
  let ra=value(await a.call('live_read',{target:oldA})),rb=value(await b.call('live_read',{target:oldB}));
  assert.equal(value(await a.call('live_import',{target:oldA,basis:ra.basis,scene:{version:1,objects:[shape('10000000000000000000000000000001')]}})).status,'applied');
  assert.equal(value(await b.call('live_import',{target:oldB,basis:rb.basis,scene:{version:1,objects:[shape('10000000000000000000000000000002')]}})).status,'applied');
  ra=value(await a.call('live_read',{target:oldA}));rb=value(await b.call('live_read',{target:oldB}));
  assert.notEqual(ra.scene.objects[0].id,rb.scene.objects[0].id);
  assert.equal(value(await a.call('live_patch',{target:oldA,basis:ra.basis,changes:[change(ra.scene.objects[0],2)]})).status,'applied');
  ra=value(await a.call('live_read',{target:oldA}));assert.equal(ra.scene.objects[0].transform[4],32);
  await evaluate("window.p0.arm('a')");const before=await evaluate("window.p0.completed('a')");
  const pending=a.call('live_patch',{target:oldA,basis:ra.basis,changes:[change(ra.scene.objects[0],5)]});
  await waitFor(evaluate,"window.p0.arrived('a')");ownerCommand(first,supervisor.pid);process.kill(first,'SIGKILL');
  error(await pending,'LIVE_WRITE_OUTCOME_UNKNOWN');
  await evaluate("window.p0.release('a')");await waitFor(evaluate,`window.p0.completed('a')===${before+1}`);
  assert.equal((await evaluate("window.p0.inspect('a')")).scene.objects[0].transform[4],37);
  const restarting=await next();assert.equal(restarting.type,'restarting');assert.equal(restarting.attempt,1);
  ready=await next();assert.equal(ready.type,'ready');assert.equal(ready.restarted,true);const second=ready.pid;owners.push(second);assert.notEqual(first,second);assert.ok(gone(first));
  command=ownerCommand(second,supervisor.pid);for(const secret of [liveToken,...tokens])assert.ok(!command.includes(secret));
  await evaluate("window.p0.stop('a');window.p0.stop('b')");url=`ws://127.0.0.1:${ready.port}/`;
  await evaluate(`window.p0.start('a',${JSON.stringify(url)},${JSON.stringify(liveToken)});window.p0.start('b',${JSON.stringify(url)},${JSON.stringify(liveToken)})`);
  const freshA=await waitFor(evaluate,"window.p0.target('a')"),freshB=await waitFor(evaluate,"window.p0.target('b')");
  assert.notEqual(freshA.connectionId,oldA.connectionId);assert.notEqual(freshB.connectionId,oldB.connectionId);
  let visible;
  for(let i=0;i<40;i++){const response=await a.call('live_targets');if(!response?.isError){visible=value(response);break;}await delay(100);}
  assert.deepEqual(visible,[]);assert.equal(await evaluate("window.p0.completed('a')"),before+1);
  send(supervisor,{type:'authorize',requestId:'restore-a',sessionId:'same-session',canvasId:'a'});let auth=await next();assert.equal(auth.type,'authorized');assert.equal(auth.requestId,'restore-a');
  error(await a.call('live_read',{target:oldA}),'LIVE_TARGET_UNAVAILABLE');error(await b.call('live_read',{target:freshB}),'LIVE_TARGET_UNAVAILABLE');
  ra=value(await a.call('live_read',{target:freshA}));assert.equal(ra.scene.objects[0].transform[4],37);
  error(await b.call('live_patch',{target:freshA,basis:ra.basis,changes:[change(ra.scene.objects[0],1)]}),'LIVE_TARGET_UNAVAILABLE');
  assert.equal(value(await a.call('live_patch',{target:freshA,basis:ra.basis,changes:[change(ra.scene.objects[0],1)]})).status,'applied');
  ra=value(await b.call('live_read',{target:freshA}));assert.equal(ra.scene.objects[0].transform[4],38);
  assert.equal(value(await b.call('live_patch',{target:freshA,basis:ra.basis,changes:[change(ra.scene.objects[0],1)]})).status,'applied');
  send(supervisor,{type:'authorize',requestId:'restore-b',sessionId:'same-session',canvasId:'b'});auth=await next();assert.equal(auth.type,'authorized');assert.equal(auth.requestId,'restore-b');
  error(await b.call('live_read',{target:oldB}),'LIVE_TARGET_UNAVAILABLE');
  error(await a.call('live_read',{target:freshB}),'LIVE_TARGET_UNAVAILABLE');rb=value(await b.call('live_read',{target:freshB}));assert.equal(rb.scene.objects[0].id,'10000000000000000000000000000002');
  assert.equal(value(await b.call('live_read',{target:freshA})).scene.objects[0].transform[4],39);
  await Promise.all(clients.map(c=>c.close()));clients.length=0;
  await evaluate("window.p0.stop('a');window.p0.stop('b')");send(supervisor,{type:'shutdown'});assert.equal((await next()).type,'stopped');await exitWithin(supervisor);assert.equal(supervisor.exitCode,0);assert.ok(owners.every(gone));
  // Also verify that losing the supervisor closes the owner control channel.
  orphanSupervisor=launch();orphanSupervisor.stderr.on('data',()=>{});const orphanNext=monitor(orphanSupervisor);
  const orphanReady=await orphanNext();assert.equal(orphanReady.type,'ready');const third=orphanReady.pid;owners.push(third);ownerCommand(third,orphanSupervisor.pid);
  orphanSupervisor.kill('SIGKILL');await exitWithin(orphanSupervisor);orphanSupervisor=undefined;
  for(let i=0;i<120&&!gone(third);i++)await delay(50);
  assert.ok(gone(third));await assert.rejects(access(path.join(directory,'broker.sock')),{code:'ENOENT'});
  console.log(JSON.stringify({status:'passed',browserVersion,ownerPids:owners,sdkSha256:createHash('sha256').update(await readFile(`${sdk}/internal/axiom.wasm`)).digest('hex'),agentSha256:createHash('sha256').update(await readFile(agent)).digest('hex'),runtimeBuild:await evaluate("window.p0.build('a')")}));
 } finally {
  await evaluate("window.p0.stop('a');window.p0.stop('b')").catch(()=>{});
  for(const c of clients){c.process.stdin.destroy();if(c.process.exitCode===null&&c.process.signalCode===null)c.process.kill();await exitWithin(c.process).catch(()=>{});}
  if(rival){rival.stdin.end();try{await exitWithin(rival);}catch{rival.kill();await exitWithin(rival).catch(()=>{});}}
  if(orphanSupervisor){orphanSupervisor.stdin.end();try{await exitWithin(orphanSupervisor);}catch{orphanSupervisor.kill();await exitWithin(orphanSupervisor).catch(()=>{});}}
  if(supervisor.exitCode===null&&supervisor.signalCode===null){supervisor.stdin.end();try{await exitWithin(supervisor);}catch{supervisor.kill();await exitWithin(supervisor).catch(()=>{});}}
  for(const pid of owners)if(!gone(pid)&&isOurOwner(pid,directory)){try{process.kill(pid,'SIGKILL');}catch(e){if(e.code!=='ESRCH')throw e;}}
 }
});
} finally {await rm(directory,{recursive:true,force:true});}
