import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {randomBytes, createHash} from 'node:crypto';
import {createInterface} from 'node:readline';
import {readFile} from 'node:fs/promises';
import {withBrowser} from '../../../verification/mcp-p0-e2e/browser-harness.mjs';

const sdk=process.env.AXIOM_P0_WEB_SDK, agent=process.env.AXIOM_P0_AGENT_PATH, binary=process.env.AXIOM_NATIVE_BINARY;
if (!sdk || !agent || !binary) throw Error('Set AXIOM_P0_WEB_SDK, AXIOM_P0_AGENT_PATH and AXIOM_NATIVE_BINARY');
const html=`<!doctype html><meta charset="utf-8"><div id="a" style="width:400px;height:300px"></div><div id="b" style="width:400px;height:300px"></div><script type="module">
import {createRuntime} from '/sdk/axiom.mjs'; import {createLiveAgent} from '/agent.mjs';
class NamedSocket extends WebSocket {send(data){const m=JSON.parse(data);if(m.method==='session.register'){m.params.sessionName='同名';m.params.canvasName='同名';}super.send(JSON.stringify(m));}}
try {
 const boards={};
 for(const [name,doc] of [['a','19700000000000000000000000000001'],['b','19700000000000000000000000000002']]) {
  const runtime=await createRuntime({mount:document.getElementById(name),documentId:doc,permission:'localSingleUser'});
  let gate,release,arrived=false,completed=0;
  const controller={exportSceneJson:()=>runtime.exportSceneJson(),importSceneJson:(...args)=>runtime.importSceneJson(...args),exportImage:(...args)=>runtime.exportImage(...args),readBuildInfo:()=>runtime.readBuildInfo(),
   applyScenePatchAtomic:(...args)=>runtime.applyScenePatchAtomic(...args),
   async applyScenePatch(...args){if(gate){arrived=true;await gate;gate=undefined;}try{return await runtime.applyScenePatch(...args);}finally{completed++;}}};
  const agent=createLiveAgent({controller,sessionId:'same-session',canvasId:name,WebSocket:NamedSocket,reconnectDelay:100});
  boards[name]={agent,runtime,arm:()=>{arrived=false;gate=new Promise(r=>release=r);},arrived:()=>arrived,release:()=>release(),completed:()=>completed};
 }
 window.p0={start:(n,url,token)=>boards[n].agent.start({url,token}),stop:n=>boards[n].agent.stop(),target:n=>boards[n].agent.target,state:n=>boards[n].agent.state,
  inspect:n=>boards[n].runtime.exportSceneJson(),build:n=>boards[n].runtime.readBuildInfo(),arm:n=>boards[n].arm(),arrived:n=>boards[n].arrived(),release:n=>boards[n].release(),completed:n=>boards[n].completed(),
  async external(n){const r=boards[n].runtime;const before=await r.exportSceneJson();const object=before.scene.objects[0];const after={...object,transform:[...object.transform.slice(0,4),object.transform[4]+3,object.transform[5]]};return r.applyScenePatch([{action:'update',before:object,after}],{basis:before.basis});}};
}catch(e){window.p0error=String(e?.stack||e);}
</script>`;
const shape=id=>({id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}});
const change=(before,dx)=>({action:'update',before,after:{...before,transform:[...before.transform.slice(0,4),before.transform[4]+dx,before.transform[5]]}});
const delay=ms=>new Promise(r=>setTimeout(r,ms));
async function waitFor(evaluate, expression) {for(let i=0;i<300;i++){const value=await evaluate(expression);if(value)return value;await delay(50);}throw Error(`Timed out: ${expression}`);}
await withBrowser({sdk,agent,html},async({origin,evaluate,browserVersion})=>{
 const token=randomBytes(32).toString('hex');
 const child=spawn(binary,['mcp','--live-port','0','--live-origin',origin],{env:{...process.env,AXIOM_LIVE_TOKEN:token},stdio:['pipe','pipe','pipe']});
 let stderr=''; const portPromise=new Promise((resolve,reject)=>{child.stderr.on('data',b=>{stderr+=b.toString();const m=stderr.match(/listening on 127\.0\.0\.1:(\d+)/);if(m)resolve(+m[1]);});child.once('exit',()=>reject(Error('CLI exited before readiness')));});
 const pending=new Map();let next=0;
 createInterface({input:child.stdout}).on('line',line=>{const message=JSON.parse(line);const p=pending.get(message.id);if(p){pending.delete(message.id);message.error?p.reject(Error(JSON.stringify(message.error))):p.resolve(message.result);}});
 const rpc=(method,params={})=>new Promise((resolve,reject)=>{const id=++next;pending.set(id,{resolve,reject});child.stdin.write(JSON.stringify({jsonrpc:'2.0',id,method,params})+'\n');});
 const notify=method=>child.stdin.write(JSON.stringify({jsonrpc:'2.0',method})+'\n');
 const call=(name,args={})=>rpc('tools/call',{name,arguments:args});
 const value=r=>{assert.notEqual(r.isError,true,JSON.stringify(r));return JSON.parse(r.content.find(c=>c.type==='text').text);};
 const error=(r,code)=>{assert.equal(r.isError,true,JSON.stringify(r));assert.match(r.content[0].text,new RegExp(code));assert.ok(!r.content[0].text.includes(token));};
 try {
  const port=await portPromise,url=`ws://127.0.0.1:${port}/`;
  await rpc('initialize',{protocolVersion:'2025-06-18',capabilities:{},clientInfo:{name:'real-web',version:'1'}});notify('notifications/initialized');
  await evaluate(`window.p0.start('a',${JSON.stringify(url)},${JSON.stringify(token)});window.p0.start('b',${JSON.stringify(url)},${JSON.stringify(token)})`);
  const a=await waitFor(evaluate,"window.p0.target('a')"),b=await waitFor(evaluate,"window.p0.target('b')");assert.notDeepEqual(a,b);
  const sessions=value(await call('live_sessions'));assert.equal(sessions.length,1);assert.equal(sessions[0].canvases.length,2);assert.ok(sessions[0].canvases.every(c=>c.canvasName==='同名'&&c.sessionName==='同名'));
  const initialA=value(await call('live_read',{target:a})),initialB=value(await call('live_read',{target:b}));
  error(await call('live_import',{target:a,basis:initialB.basis,scene:{version:1,objects:[]}}),'LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
  assert.equal(value(await call('live_import',{target:a,basis:initialA.basis,scene:{version:1,objects:[shape('10000000000000000000000000000001')]}})).status,'applied');
  assert.equal(value(await call('live_import',{target:b,basis:initialB.basis,scene:{version:1,objects:[shape('10000000000000000000000000000002')]}})).status,'applied');
  let ra=value(await call('live_read',{target:a})),rb=value(await call('live_read',{target:b}));assert.notEqual(ra.scene.objects[0].id,rb.scene.objects[0].id);
  const selected=sessions[0].canvases.find(c=>c.target.canvasId==='a');
  if(selected.capabilities.includes('scene.patchAtomic')) {
    const result=value(await call('live_patch_atomic',{target:a,basis:ra.basis,changes:[{action:'add',after:shape('10000000000000000000000000000003')}]}));assert.equal(result.status,'applied');
    ra=value(await call('live_read',{target:a}));assert.equal(ra.scene.objects.length,2);
    error(await call('live_patch_atomic',{target:a,basis:ra.basis,changes:[{action:'add',after:shape('10000000000000000000000000000004')},change(ra.scene.objects[0],2)]}),'LIVE_WRITE_OUTCOME_UNKNOWN');
    ra=value(await call('live_read',{target:a}));assert.equal(ra.scene.objects.length,2);assert.ok(!ra.scene.objects.some(o=>o.id==='10000000000000000000000000000004'));
  }
  else error(await call('live_patch_atomic',{target:a,basis:ra.basis,changes:[]}),'LIVE_CAPABILITY_UNSUPPORTED');
  assert.equal((await evaluate("window.p0.external('a')")).status,'applied');
  error(await call('live_patch',{target:a,basis:ra.basis,changes:[change(ra.scene.objects[0],4)]}),'LIVE_WRITE_OUTCOME_UNKNOWN');
  ra=value(await call('live_read',{target:a}));assert.equal(value(await call('live_read',{target:b})).scene.objects[0].transform[4],rb.scene.objects[0].transform[4]);
  await evaluate("window.p0.arm('a')"); const count=await evaluate("window.p0.completed('a')");
  const patch=call('live_patch',{target:a,basis:ra.basis,changes:[change(ra.scene.objects[0],5)]});await waitFor(evaluate,"window.p0.arrived('a')");
  await evaluate("window.p0.stop('a')");error(await patch,'LIVE_WRITE_OUTCOME_UNKNOWN');await evaluate("window.p0.release('a')");await waitFor(evaluate,`window.p0.completed('a')===${count+1}`);
  await evaluate(`window.p0.start('a',${JSON.stringify(url)},${JSON.stringify(token)})`);const a2=await waitFor(evaluate,"window.p0.target('a')");assert.notEqual(a2.connectionId,a.connectionId);
  error(await call('live_read',{target:a}),'LIVE_TARGET_UNAVAILABLE');ra=value(await call('live_read',{target:a2}));assert.equal(ra.scene.objects[0].transform[4],38);
  assert.equal(value(await call('live_revoke',{target:a2})).revoked,true);error(await call('live_read',{target:a2}),'LIVE_TARGET_UNAVAILABLE');assert.equal(value(await call('live_read',{target:b})).scene.objects[0].id,'10000000000000000000000000000002');
  console.log(JSON.stringify({status:'passed',browserVersion,sdkSha256:createHash('sha256').update(await readFile(`${sdk}/internal/axiom.wasm`)).digest('hex'),agentSha256:createHash('sha256').update(await readFile(agent)).digest('hex'),atomicAdvertised:selected.capabilities.includes('scene.patchAtomic'),runtimeBuild:await evaluate("window.p0.build('a')")}));
 } finally {await evaluate("window.p0.stop('a');window.p0.stop('b')").catch(()=>{});child.stdin.end();await Promise.race([new Promise(r=>child.once('exit',r)),delay(5000).then(()=>child.kill())]);}
});
