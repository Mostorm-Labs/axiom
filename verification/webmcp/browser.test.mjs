import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {spawn} from 'node:child_process';
import {mkdtemp,readFile,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {closeBrowser} from '../web-test-cleanup.mjs';

const sdk=process.env.AXIOM_W3_WEB_SDK;
const chrome=process.env.AXIOM_W3_CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const adapter=new URL('../../demos/webmcp/adapter.mjs',import.meta.url);
const html=`<!doctype html><div id="a" style="width:600px;height:400px"></div><div id="b" style="width:600px;height:400px"></div><script type="module">
import {createController,createWebCommandClient} from '/sdk/axiom.mjs';import {createWebMcpAdapter} from '/adapter.mjs';
try {
 const a=await createController({mount:document.querySelector('#a'),documentId:'11111111111111111111111111111111',permission:'localSingleUser'});
 const b=await createController({mount:document.querySelector('#b'),documentId:'22222222222222222222222222222222',permission:'localSingleUser'});
 const commands=createWebCommandClient(), adapter=createWebMcpAdapter({commands});let grant=true,lose=false,writes=0;
 const wrapped={readBuildInfo:()=>a.readBuildInfo(),exportSceneJson:()=>a.exportSceneJson(),exportImage:x=>a.exportImage(x),importSceneJson:(...x)=>a.importSceneJson(...x),applyScenePatchAtomic:(...x)=>a.applyScenePatchAtomic(...x),async applyScenePatch(...x){writes++;const r=await a.applyScenePatch(...x);if(lose){lose=false;throw Error('injected response loss');}return r;}};
 const target=id=>({sessionId:id,canvasId:'same',connectionId:'route'}), select=(id,c)=>adapter.select({target:target(id),controller:c,authorize:()=>grant});
 const get=async name=>(await document.modelContext.getTools()).find(t=>t.name===name);
 const invoke=async(name,args={})=>{const raw=await document.modelContext.executeTool(await get(name),args);const x=typeof raw==='string'?JSON.parse(raw):raw;if(!x.ok)throw Object.assign(Error(x.code),{code:x.code});return x.result;};
 const code=async f=>{try{await f();return 'SUCCESS';}catch(e){return e.code||e.message||String(e);}};
 window.p0={async run(){
  const first=await select('one',wrapped);if(!adapter.supported){await a.close();await b.close();return {supported:false,first};}
  const names=(await document.modelContext.getTools()).map(t=>t.name);const saved=await get('axiom_read');let read=await invoke('axiom_read');
  const shape={id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};
  const add=await invoke('axiom_patch',{basis:read.basis,changes:[{action:'add',after:shape}]});read=await invoke('axiom_read');
  const image=await invoke('axiom_screenshot');const bitmap=await createImageBitmap(await (await fetch('data:image/png;base64,'+image.base64)).blob());
  const conflict=await code(()=>invoke('axiom_patch',{basis:read.basis,changes:[{action:'remove',before:{...read.scene.objects[0],width:read.scene.objects[0].width+1}}]}));
  read=await invoke('axiom_read');lose=true;const lost=await code(()=>invoke('axiom_patch',{basis:read.basis,changes:[{action:'update',before:read.scene.objects[0],after:{...read.scene.objects[0],transform:[1,0,0,1,50,30]}}]}));
  const count=writes,retry=await code(()=>invoke('axiom_patch',{basis:read.basis,changes:[]})),reread=await invoke('axiom_read');
  const exported=await invoke('axiom_export'), status=await invoke('axiom_status');
  const partial=await invoke('axiom_patch',{basis:reread.basis,changes:[{action:'add',after:{...shape,id:'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',transform:[1,0,0,1,200,30]}},{action:'add',after:{id:'cccccccccccccccccccccccccccccccc',kind:'text',transform:[1,0,0,1,20,180],content:'text',width:100,fontId:'99999999999999999999999999999999'}}]});
  const partialWrites=writes,partialRetry=await code(()=>invoke('axiom_patch',{basis:reread.basis,changes:[]}));const afterPartial=await invoke('axiom_read');
  await select('two',b);const old=await code(()=>document.modelContext.executeTool(saved,{}));const other=await invoke('axiom_read');grant=false;const denied=await code(()=>invoke('axiom_read'));adapter.revoke();const remaining=(await document.modelContext.getTools()).map(t=>t.name);adapter.dispose();await a.close();await b.close();
  return {supported:true,names,add,conflict,lost,retry,writes,count,partial,partialWrites,partialRetry,afterPartial:afterPartial.scene.objects.length,exported:exported.scene.objects.length,status,x:reread.scene.objects[0].transform[4],other:other.scene.objects.length,old,denied,remaining,image:{width:bitmap.width,height:bitmap.height}};
 }};
}catch(e){window.p0error=e.stack||String(e)}</script>`;

test('isolated Chrome, actual WebMCP and SDK/WASM', {timeout:300000},async()=>{
 assert(sdk && path.isAbsolute(sdk),'set AXIOM_W3_WEB_SDK to the matching built SDK directory');
 const server=createServer(async(req,res)=>{try{const p=new URL(req.url,'http://localhost').pathname;let data;if(p==='/'){res.setHeader('content-type','text/html');data=html;}else if(p==='/adapter.mjs'){res.setHeader('content-type','text/javascript');data=await readFile(adapter);}else if(p.startsWith('/sdk/')){const f=path.resolve(sdk,'.'+p.slice(4));if(!f.startsWith(path.resolve(sdk)+path.sep))throw Error();res.setHeader('content-type',f.endsWith('.wasm')?'application/wasm':'text/javascript');data=await readFile(f);}else throw Error();res.end(data);}catch{res.writeHead(404);res.end();}});
 const profile=await mkdtemp(path.join(tmpdir(),'axiom-w3-chrome-'));let browser,socket;
 try{
  await new Promise(r=>server.listen(0,'127.0.0.1',r));const origin=`http://127.0.0.1:${server.address().port}`;
  const flags=process.env.AXIOM_W3_FLAGS === 'none'?[]:['--enable-features=WebMCP'];
  browser=spawn(chrome,['--headless=new','--no-first-run','--no-default-browser-check','--enable-unsafe-swiftshader','--use-angle=swiftshader','--remote-debugging-address=127.0.0.1','--remote-debugging-port=0',`--user-data-dir=${profile}`,...flags,'about:blank'],{stdio:'ignore'});
  let spawnError;browser.on('error',error=>{spawnError=error;});
  let port;for(let i=0;i<450;i++){if(spawnError)throw spawnError;if(browser.exitCode!==null||browser.signalCode!==null)throw Error('Chrome exited before its debugging endpoint');try{port=(await readFile(path.join(profile,'DevToolsActivePort'),'utf8')).split('\n')[0];break;}catch{await new Promise(r=>setTimeout(r,100));}}assert(port,'Chrome startup timeout');
  const version=await fetch(`http://127.0.0.1:${port}/json/version`).then(r=>r.json());const page=await fetch(`http://127.0.0.1:${port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.addEventListener('open',resolve,{once:true});socket.addEventListener('error',reject,{once:true});});
  let id=0;const pending=new Map();socket.addEventListener('message',e=>{const m=JSON.parse(e.data);if(m.id&&pending.has(m.id)){const p=pending.get(m.id);pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}});
  const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id;const timer=setTimeout(()=>{pending.delete(n);reject(Error(`CDP timeout: ${method}`));},90000);pending.set(n,{resolve,reject,timer});socket.send(JSON.stringify({id:n,method,params}));});
  const evaluate=async expression=>{const out=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(out.exceptionDetails)throw Error(JSON.stringify(out.exceptionDetails));return out.result.value;};
  await send('Runtime.enable');await send('Page.enable');await send('Page.navigate',{url:origin});for(let i=0;i<600;i++){if(await evaluate('Boolean(window.p0||window.p0error)'))break;await new Promise(r=>setTimeout(r,100));}const failure=await evaluate('window.p0error||null');assert.equal(failure,null);assert(await evaluate('Boolean(window.p0)'));
  const result=await evaluate('window.p0.run()');console.log(JSON.stringify({browser:version.Browser,flags,result}));
  if(process.env.AXIOM_W3_FLAGS==='none' && !result.supported) {assert.deepEqual(result.first,{supported:false,registered:[]});return;}
  assert.equal(result.supported,true);assert(result.names.includes('axiom_read'));assert(result.names.includes('axiom_screenshot'));assert.equal(result.add.status,'applied');assert.equal(result.conflict,'LIVE_WRITE_OUTCOME_UNKNOWN');assert.equal(result.lost,'LIVE_WRITE_OUTCOME_UNKNOWN');assert.equal(result.retry,'LIVE_READ_REQUIRED_NOT_DISPATCHED');assert.equal(result.partialRetry,'LIVE_READ_REQUIRED_NOT_DISPATCHED');assert.equal(result.writes,result.partialWrites);assert.equal(result.partialWrites,result.count+1);assert(result.partial.failed);assert.equal(result.afterPartial,2);assert.equal(result.exported,1);assert(result.status.methods.includes('scene.read'));assert.equal(result.x,50);assert.equal(result.other,0);assert.notEqual(result.old,'SUCCESS');assert.equal(result.denied,'WEBMCP_ACCESS_DENIED');assert.equal(result.remaining.length,0);assert(result.image.width>0 && result.image.height>0);
 }finally{try{await closeBrowser(browser,socket);}finally{socket?.close();await new Promise(r=>server.close(r));await rm(profile,{recursive:true,force:true,maxRetries:30,retryDelay:250});}}
});
