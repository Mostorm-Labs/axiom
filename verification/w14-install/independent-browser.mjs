// Independent Web SDK process. The AXMB codec belongs to this test application;
// it is copied from the installed host, not exposed as an SDK entry point.
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {createServer} from 'node:http';
import {mkdir,readFile,realpath,writeFile} from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';

const [webArg,consumerArg,nativeArg,inputArg,outputArg,revision]=process.argv.slice(2);
if(!revision)throw Error('usage: independent-browser.mjs WEB_SDK CONSUMER NATIVE_SDK INPUT NEW_OUTPUT REVISION');
const web=await realpath(webArg),consumer=await realpath(consumerArg),native=await realpath(nativeArg),input=await realpath(inputArg),out=path.resolve(outputArg);
await mkdir(out,{mode:0o700});const profile=path.join(out,'chrome-profile'),home=path.join(out,'home');await mkdir(profile);await mkdir(home);
const root=path.join(consumer,'node_modules/@mostorm/axiom-headless-local');
const nodeHost=path.join(root,'sdk/native/node');
const {createHeadlessHost}=await import(pathToFileURL(path.join(nodeHost,'controller.mjs')));
const {openProjectBundle,decodeProjectBundle}=await import(pathToFileURL(path.join(nodeHost,'project-bundle.mjs')));
const sha=b=>createHash('sha256').update(b).digest('hex'),source=await readFile(input),sourceSha=sha(source);
const objectId='cccccccccccccccccccccccccccccccd';
const page=`<!doctype html><div id="mount" style="width:512px;height:512px"></div><script type="module">
import {createController} from '/sdk/axiom.mjs';
import {openProjectBundle,captureProjectBundle} from '/project-bundle.mjs';
window.run=async()=>{
  const bytes=new Uint8Array(await (await fetch('/input')).arrayBuffer());
  const host={open:(options,snapshot)=>createController({mount:document.querySelector('#mount'),documentId:options.documentId,permission:options.permission,restore:{bytes:snapshot,metadata:options.restore}})};
  const {controller:c,project}=await openProjectBundle(host,bytes);
  try {
    const resources=async()=> (await c.resources.list()).entries.map(({resourceId,kind,sha256,byteLength})=>({resourceId,kind,sha256,byteLength:String(byteLength)})).sort((a,b)=>a.resourceId.localeCompare(b.resourceId));
    const objects=async()=> (await c.queryObjects()).objects.map(({objectId,kind,transform})=>({objectId,kind,transform})).sort((a,b)=>a.objectId.localeCompare(b.objectId));
    const hash=async bytes=>Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes)),x=>x.toString(16).padStart(2,'0')).join('');
    const info=await c.readBuildInfo(),before=await c.readState(),id='${objectId}';
    const beforeObjects=await objects(),beforeResources=await resources(),beforePng=await hash((await c.exportImage({format:'png'})).bytes);
    const existingShape=await c.readShape('aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab');
    const made=await c.createShape({objectId:id,generation:before.generation,kind:'rectangle',bounds:{x:160,y:60,width:35,height:30}});
    const after=await c.readState(),shape=await c.readShape(made.objectId),png=(await c.exportImage({format:'png'})).bytes,afterPng=await hash(png);
    const afterObjects=await objects(),afterResources=await resources();
    if(!(await fetch('/png',{method:'POST',body:png})).ok)throw Error('PNG_OUTPUT_FAILED');
    const next=(BigInt(project.manifest.documentRevision)+1n).toString();
    const result=await captureProjectBundle(c,before.documentId,next,project);
    if(!(await fetch('/output',{method:'POST',body:result})).ok)throw Error('PROJECT_OUTPUT_FAILED');
    return {info,before:before.objects,after:after.objects,objectId:shape.id,shape,existingShape,beforeObjects,afterObjects,beforeResources,afterResources,beforePng,afterPng};
  } finally {await c.close();}
};</script>`;
let written=false,pngWritten=false;
const server=createServer(async(req,res)=>{try {
  const route=new URL(req.url,'http://127.0.0.1').pathname;let data;
  if(route==='/'&&req.method==='GET'){res.setHeader('content-type','text/html');data=page;}
  else if(route==='/input'&&req.method==='GET')data=source;
  else if((route==='/output'||route==='/png')&&req.method==='POST') {
    if(route==='/output'?written:pngWritten)throw Error('DUPLICATE_OUTPUT');
    const chunks=[];let n=0;for await(const chunk of req){n+=chunk.length;if(n>128*1024*1024)throw Error('TOO_LARGE');chunks.push(chunk);}
    await writeFile(path.join(out,route==='/output'?'web-edited.axiom':'web.png'),Buffer.concat(chunks),{flag:'wx'});
    if(route==='/output')written=true;else pngWritten=true;data='ok';
  } else if(route==='/project-bundle.mjs'||route==='/checkpoint.mjs') {
    res.setHeader('content-type','text/javascript');data=await readFile(path.join(nodeHost,route.slice(1)));
  } else if(route.startsWith('/sdk/')) {
    const file=path.resolve(web,'.'+route.slice(4));if(!file.startsWith(web+path.sep))throw Error('INVALID_PATH');
    res.setHeader('content-type',file.endsWith('.wasm')?'application/wasm':'text/javascript');data=await readFile(file);
  } else throw Error('NOT_FOUND');res.end(data);
}catch{res.writeHead(404);res.end();}});
let browser,socket,nativeHost,controller,browserExit,stderr='';
const event=(name,fields={})=>console.error(JSON.stringify({event:name,...fields}));
const bounded=(promise,ms,label)=>new Promise((resolve,reject)=>{const timer=setTimeout(()=>reject(Error(label)),ms);promise.then(value=>{clearTimeout(timer);resolve(value);},error=>{clearTimeout(timer);reject(error);});});
try {
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  event('server_started',{port:server.address().port,sourceSha256:sourceSha});
  const chrome='/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
  browser=spawn(chrome,['--headless=new','--no-first-run','--no-default-browser-check','--use-mock-keychain','--disable-background-networking','--disable-component-update','--enable-unsafe-swiftshader','--use-angle=swiftshader','--remote-debugging-port=0',`--user-data-dir=${profile}`,'about:blank'],{env:{...process.env,HOME:home},stdio:['ignore','ignore','pipe']});
  browserExit=new Promise(resolve=>browser.once('exit',(code,signal)=>resolve({code,signal})));
  browser.stderr.on('data',x=>stderr=(stderr+x.toString()).slice(-5000));let port;
  event('browser_spawned',{pid:browser.pid});
  for(let i=0;i<900;i++){if(browser.exitCode!==null)throw Error('CHROME_EXITED '+stderr);try{port=(await readFile(path.join(profile,'DevToolsActivePort'),'utf8')).split('\n')[0];if(/^\d+$/.test(port))break;}catch{}await new Promise(r=>setTimeout(r,50));}
  assert(port,'CHROME_START_TIMEOUT');
  event('browser_ready',{port});
  const tab=await fetch(`http://127.0.0.1:${port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
  socket=new WebSocket(tab.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
  const pending=new Map();let sequence=0;socket.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
  socket.onclose=()=>{for(const p of pending.values()){clearTimeout(p.timer);p.reject(Error('CDP_CLOSED '+stderr));}pending.clear();};
  const send=(method,params={})=>new Promise((resolve,reject)=>{const id=++sequence,timer=setTimeout(()=>{pending.delete(id);reject(Error('CDP_TIMEOUT '+method+' '+stderr));},90000);pending.set(id,{resolve,reject,timer});socket.send(JSON.stringify({id,method,params}));});
  const evaluate=async expression=>{const r=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
  await send('Page.enable');await send('Runtime.enable');await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/`});
  for(let i=0;i<800&&!await evaluate('Boolean(window.run)');i++)await new Promise(r=>setTimeout(r,25));
  assert(await evaluate('Boolean(window.run)'));
  event('application_ready');
  const result=await evaluate('window.run()');assert.equal(result.info.sourceRevision,revision);assert.equal(result.info.dirty,false);
  assert.equal(result.after,result.before+1);assert.equal(result.objectId,objectId);assert(written&&pngWritten);
  assert.notEqual(result.beforePng,result.afterPng);assert(result.beforeResources.length>0,'expected resource-bearing input');
  assert.deepEqual(result.afterResources,result.beforeResources);
  for(const old of result.beforeObjects)assert.deepEqual(result.afterObjects.find(x=>x.objectId===old.objectId),old);
  event('application_saved',{before:result.before,after:result.after,resources:result.beforeResources.length});
  socket.send(JSON.stringify({id:2147483647,method:'Browser.close',params:{}}));
  const exit=await bounded(browserExit,15000,'CHROME_CLOSE_TIMEOUT');event('browser_exited',exit);
  browser.stderr.destroy();browser=undefined;
  const bytes=await readFile(path.join(out,'web-edited.axiom')),png=await readFile(path.join(out,'web.png'));
  assert.equal(bytes.subarray(0,4).toString(),'AXMB');assert.equal(png.subarray(0,8).toString('hex'),'89504e470d0a1a0a');
  const original=await decodeProjectBundle(new Uint8Array(source)),saved=await decodeProjectBundle(new Uint8Array(bytes));
  assert.equal(saved.manifest.documentId,original.manifest.documentId);assert(original.blobs.size>0);
  for(const [key,value] of original.blobs){const current=saved.blobs.get(key);assert(current);assert.equal(sha(current),sha(value));}
  nativeHost=await createHeadlessHost({library:path.join(native,'lib/axiom.framework/axiom')});
  controller=(await openProjectBundle(nativeHost,new Uint8Array(bytes))).controller;
  assert.equal((await controller.readState()).objects,result.after);
  const normalized=shape=>({...shape,generation:undefined});
  assert.deepEqual(normalized(await controller.readShape(objectId)),normalized(result.shape));
  assert.deepEqual(normalized(await controller.readShape('aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab')),normalized(result.existingShape));
  const nativeResources=(await controller.resources.list()).entries.map(({resourceId,kind,sha256,byteLength})=>({resourceId,kind,sha256,byteLength:String(byteLength)})).sort((a,b)=>a.resourceId.localeCompare(b.resourceId));
  const nativeObjects=(await controller.queryObjects()).objects.map(({objectId,kind,transform})=>({objectId,kind,transform})).sort((a,b)=>a.objectId.localeCompare(b.objectId));
  assert.deepEqual(nativeResources,result.afterResources);assert.deepEqual(nativeObjects,result.afterObjects);
  assert.equal(sha(await readFile(input)),sourceSha);
  console.log(JSON.stringify({webBuild:result.info.sdkVersion,sourceRevision:result.info.sourceRevision,before:result.before,after:result.after,
    sourceSha256:sourceSha,outputSha256:sha(bytes),pngSha256:sha(png),resources:nativeResources,originalBlobs:original.blobs.size,
    scope:'independent Web SDK consumer, not a product UI'},null,2));
} catch(error) {console.error(error.stack??String(error));throw error;
} finally {
  if(controller)await controller.close().catch(()=>{});if(nativeHost)await nativeHost.close().catch(()=>{});
  socket?.close();if(browser&&browser.exitCode===null&&browser.signalCode===null){browser.kill();try{await bounded(browserExit,5000,'CHROME_KILL_TIMEOUT');}catch{browser.kill('SIGKILL');await bounded(browserExit,5000,'CHROME_FORCE_KILL_TIMEOUT');}}browser?.stderr?.destroy();
  if(browser)event('browser_cleanup',{exitCode:browser.exitCode,signalCode:browser.signalCode,stderr});
  server.closeAllConnections?.();await new Promise(resolve=>server.close(resolve));
}
