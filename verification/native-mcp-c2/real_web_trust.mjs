// Qualification-only bridge and browser test. The server under test is native;
// this Node process translates the old loopback Agent registration and supplies
// temporary client certificates, because the published Agent has no mTLS API.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {spawn, spawnSync} from 'node:child_process';
import {createRequire} from 'node:module';
import {mkdtemp,readFile,rm} from 'node:fs/promises';
import {createServer} from 'node:http';
import {createInterface} from 'node:readline';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {withBrowser} from '../mcp-p0-e2e/browser-harness.mjs';

const {AXIOM_P0_WEB_SDK:sdk,AXIOM_P0_AGENT_PATH:agent,AXIOM_TRUSTED_TEST_HOST:binary,AXIOM_WS_PACKAGE:wsPackage}=process.env;
if (![sdk,agent,binary,wsPackage].every(v=>v&&path.isAbsolute(v))) throw Error('Set absolute SDK, Agent, test host and ws package paths');
const require=createRequire(path.join(wsPackage,'package.json'));
const {WebSocket,WebSocketServer}=require(wsPackage);
const dir=await mkdtemp(path.join(tmpdir(),'axiom-mtls-web-'));
let child, bridge, wss;
const sockets=new Map();
const pending=new Map(); let seq=0;
const trace=(...args)=>{if(process.env.AXIOM_TRUST_TEST_TRACE)console.error(...args);};
const wait=ms=>new Promise(r=>setTimeout(r,ms));
const waitFor=async fn=>{for(let i=0;i<400;i++){const result=await fn();if(result)return result;await wait(50);}throw Error('timed out');};
const shape=id=>({id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,
  style:{fill:[0.9,0.2,0.1,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}});
const move=(o,delta)=>({...o,transform:[...o.transform.slice(0,4),o.transform[4]+delta,o.transform[5]]});
const html=`<!doctype html><div id="a" style="width:400px;height:300px"></div><div id="b" style="width:400px;height:300px"></div><script type="module">
import {createRuntime} from '/sdk/axiom.mjs'; import {createLiveAgent} from '/agent.mjs';
try {
 const states={};
 for(const [name,session,id] of [['a','sa','19700000000000000000000000000001'],['b','sb','19700000000000000000000000000002']]) {
  const runtime=await createRuntime({mount:document.getElementById(name),documentId:id,permission:'localSingleUser'});
  const state={runtime,gate:null,release:null,arrived:false,completed:0};
  const controller={exportSceneJson:()=>runtime.exportSceneJson(),importSceneJson:(...args)=>runtime.importSceneJson(...args),exportImage:async(...args)=>{state.image='started';try{const x=await runtime.exportImage(...args);state.image='done';return x;}catch(e){state.image=String(e);throw e;}},
   async applyScenePatch(...args){if(state.gate){state.arrived=true;await state.gate;state.gate=null;}const r=await runtime.applyScenePatch(...args);state.completed++;return r;}};
  state.agent=createLiveAgent({controller,sessionId:session,canvasId:name,reconnectDelay:300}); states[name]=state;
 }
 window.p0={start:(name,url)=>states[name].agent.start({url,token:'test-only'}),stop:name=>states[name].agent.stop(),target:name=>states[name].agent.target,
  inspect:name=>states[name].runtime.exportSceneJson(),build:()=>states.a.runtime.readBuildInfo(),
  arm:name=>{const s=states[name];s.arrived=false;s.gate=new Promise(r=>s.release=r);},arrived:name=>states[name].arrived,
  release:name=>states[name].release(),completed:name=>states[name].completed,image:name=>states[name].image};
}catch(e){window.p0error=String(e?.stack||e);}
</script>`;
try {
 for(const name of ['server','a','b']) {
  const p=spawnSync(process.env.AXIOM_OPENSSL||'openssl',['req','-x509','-newkey','rsa:2048','-nodes','-days','1','-subj',`/CN=${name}`,
   '-addext','basicConstraints=critical,CA:FALSE','-addext',`extendedKeyUsage=${name==='server'?'serverAuth':'clientAuth'}`,
   '-keyout',`${dir}/${name}.key`,'-out',`${dir}/${name}.crt`],{stdio:'ignore'});
  if(p.status!==0)throw Error('temporary certificate creation failed');
 }
 child=spawn(binary,[dir],{stdio:['pipe','pipe','inherit']});
 let readyResolve;const ready=new Promise(r=>readyResolve=r);
 createInterface({input:child.stdout}).on('line',line=>{const m=JSON.parse(line);trace('host reply',m.id,m.error||'ok');if(m.port)readyResolve(m.port);else if(pending.has(m.id)){const p=pending.get(m.id);pending.delete(m.id);m.error?p.reject(Error(m.error)):p.resolve(m.result);}});
 child.on('exit',()=>{for(const p of pending.values())p.reject(Error('test host exited'));pending.clear();});
 const port=await Promise.race([ready,wait(10000).then(()=>{throw Error('test host startup timeout');})]);
 const command=(op,other={})=>new Promise((resolve,reject)=>{const id=++seq;trace('host command',id,op,other.method||'');pending.set(id,{resolve,reject});child.stdin.write(JSON.stringify({id,op,...other})+'\n');});
 bridge=createServer();wss=new WebSocketServer({server:bridge,perMessageDeflate:false});
 wss.on('connection',(local,request)=>{
  const name=request.url==='/a'?'a':request.url==='/b'?'b':null;if(!name){local.terminate();return;}
  const remote=new WebSocket(`wss://127.0.0.1:${port}/`,{cert:require('fs').readFileSync(`${dir}/${name}.crt`),key:require('fs').readFileSync(`${dir}/${name}.key`),
    ca:require('fs').readFileSync(`${dir}/server.crt`),servername:'server',origin:'http://test-bridge',rejectUnauthorized:true,perMessageDeflate:false});
  sockets.set(name,{local,remote});const queue=[];let first=true;
  const forward=message=>{if(remote.readyState===WebSocket.OPEN)remote.send(message);else queue.push(message);};
  remote.on('open',()=>{for(const message of queue)remote.send(message);queue.length=0;});
  remote.on('message',(data,binary)=>{if(binary){local.terminate();return;}trace('bridge to browser',name,JSON.parse(data.toString()).method||'ack');if(local.readyState===WebSocket.OPEN)local.send(data.toString());});
  local.on('message',(data,binary)=>{if(binary){local.terminate();return;}let m;try{m=JSON.parse(data.toString());}catch{local.terminate();return;}
    if(first){first=false;if(m.method!=='session.register'||m.params?.protocol!=='axiom-live/1'||m.params?.canvasId!==name||m.params?.sessionId!==(name==='a'?'sa':'sb')){local.terminate();return;}
      m.params.protocol='axiom-live-trusted/1';delete m.params.token;}
    trace('bridge to host',name,m.method||'response');forward(JSON.stringify(m));});
  local.on('error',()=>{});remote.on('error',()=>{});
  local.on('close',()=>remote.terminate());remote.on('close',()=>local.terminate());
 });
 await new Promise(resolve=>bridge.listen(0,'127.0.0.1',resolve));
 const bridgePort=bridge.address().port;
 let wasm;try{wasm=await readFile(path.join(sdk,'internal/axiom.wasm'));}catch{wasm=await readFile(path.join(sdk,'axiom.wasm'));}
 const sha=createHash('sha256').update(wasm).digest('hex');
 await withBrowser({sdk,agent,html},async({evaluate,browserVersion})=>{
  for(const name of ['a','b'])await evaluate(`window.p0.start('${name}','ws://127.0.0.1:${bridgePort}/${name}')`);
  let a=await waitFor(()=>evaluate("window.p0.target('a')")),b=await waitFor(()=>evaluate("window.p0.target('b')"));
  await waitFor(async()=>((await command('targets')).length===2));
  const call=(target,method,args={})=>command('call',{target,method,args});
  for(const [target,id] of [[a,'10000000000000000000000000000001'],[b,'10000000000000000000000000000002']]) {
   let read=await call(target,'scene.read');assert.equal(read.scene.objects.length,0);
   const imported=await call(target,'scene.import',{basis:read.basis,scene:{version:1,objects:[shape(id)]}});assert.equal(imported.status,'applied');
   read=await call(target,'scene.read');const before=read.scene.objects[0];
   const patch=await call(target,'scene.patch',{basis:read.basis,changes:[{action:'update',before,after:move(before,11)}]});assert.equal(patch.status,'applied');
   read=await call(target,'scene.read');assert.equal(read.scene.objects[0].transform[4],41);
   const shot=call(target,'scene.screenshot');
   if(process.env.AXIOM_TRUST_TEST_TRACE) { await wait(1000);trace('browser screenshot',target.canvasId,await evaluate(`window.p0.image('${target.canvasId}')`)); }
   const image=await shot;assert.equal(image.mimeType,'image/png');
   const decoded=await evaluate(`(async()=>{const x=Uint8Array.from(atob(${JSON.stringify(image.data)}),c=>c.charCodeAt(0));const b=await createImageBitmap(new Blob([x],{type:'image/png'}));const c=document.createElement('canvas');c.width=b.width;c.height=b.height;const k=c.getContext('2d');k.drawImage(b,0,0);const p=k.getImageData(0,0,c.width,c.height).data;let colored=0;for(let i=0;i<p.length;i+=4)if(p[i+3]&&p[i]!==p[i+1])colored++;return {width:b.width,height:b.height,colored}})()`);
   assert.equal(decoded.width,image.width);assert.equal(decoded.height,image.height);assert.ok(decoded.width>0&&decoded.height>0&&decoded.colored>0);
  }
  await command('revoke-a');await evaluate("window.p0.stop('a')");
  await assert.rejects(call(a,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
  assert.equal((await call(b,'scene.read')).scene.objects[0].transform[4],41);
  const before=await call(b,'scene.read'),obj=before.scene.objects[0],completed=await evaluate("window.p0.completed('b')");
  await evaluate("window.p0.arm('b')");
  const write=call(b,'scene.patch',{basis:before.basis,changes:[{action:'update',before:obj,after:move(obj,7)}]});
  await waitFor(()=>evaluate("window.p0.arrived('b')"));sockets.get('b').remote.terminate();
  await assert.rejects(write,/LIVE_WRITE_OUTCOME_UNKNOWN/);
  await evaluate("window.p0.release('b')");await waitFor(async()=>await evaluate("window.p0.completed('b')")===completed+1);
  const old=b;b=await waitFor(async()=>{const target=await evaluate("window.p0.target('b')");return target&&target.connectionId!==old.connectionId?target:null;});
  await waitFor(async()=>{try{await call(b,'scene.read');return true;}catch{return false;}});
  assert.equal((await call(b,'scene.read')).scene.objects[0].transform[4],48);
  assert.equal(await evaluate("window.p0.completed('b')"),completed+1);
  await assert.rejects(call(old,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
  console.log(JSON.stringify({browser:browserVersion,build:await evaluate('window.p0.build()'),wasmSha256:sha,bridge:'test-only WebSocket translation and mTLS client',twoRealBoards:process.env.AXIOM_TEST_MOCK!=='1',unknownWrite:'applied once; not replayed'}));
  await evaluate("window.p0.stop('b')");
 });
} finally {
 trace('cleanup bridge');
 if(wss){for(const s of wss.clients)s.terminate();await new Promise(r=>wss.close(r));}
 trace('cleanup listener');
 if(bridge)await new Promise(r=>bridge.close(r));
 trace('cleanup host');
 if(child){child.stdin.end();await Promise.race([new Promise(r=>child.once('exit',r)),wait(5000)]);if(child.exitCode===null)child.kill();}
 await rm(dir,{recursive:true,force:true});
 trace('cleanup done');
}
