import test from 'node:test';
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {createHash} from 'node:crypto';
import {mkdir,mkdtemp,readFile,realpath,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {launchChrome} from '../../packages/axiom-mcp/test/chrome-probe.mjs';
import {closeBrowser} from '../web-test-cleanup.mjs';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {openProjectBundle} from '../../sdk/native/node/project-bundle.mjs';
import {createExclusiveOwner} from '../../packages/axiom-mcp/headless/owner.mjs';

const web=process.env.AXIOM_W6_WEB_SDK,native=process.env.AXIOM_W6_NATIVE_SDK,sample=process.env.AXIOM_W6_PROJECT_SAMPLE;
const chrome=process.env.AXIOM_W6_CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const sha=b=>createHash('sha256').update(b).digest('hex');
const html=`<!doctype html><div id="mount" style="width:512px;height:512px"></div><script type="module">
import {createController} from '/sdk/axiom.mjs';
import {openProjectBundle,captureProjectBundle} from '/project-bundle.mjs';
const digest=async b=>Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',b)),x=>x.toString(16).padStart(2,'0')).join('');
window.run=async()=>{
 const source=new Uint8Array(await (await fetch('/sample')).arrayBuffer());
 const host={open:async(options,snapshot)=>createController({mount:document.querySelector('#mount'),documentId:options.documentId,
   permission:options.permission,restore:{bytes:snapshot,metadata:options.restore}})};
 const {controller:c,project}=await openProjectBundle(host,source,{resolveResource:async entry=>{
   const resource=entry.resourceId==='0202fc00000000000000000000000000'?'/font':entry.resourceId==='1003fc00000000000000000000000000'?'/font-exc':null;
   return resource?new Uint8Array(await (await fetch(resource)).arrayBuffer()):undefined;
 }});
 try {
   const before=await c.readState();
   const made=await c.createShape({kind:'rectangle',bounds:{x:40,y:40,width:40,height:30}});
   const shape=await c.readShape(made.objectId),state=await c.readState();
   const resources=(await c.resources.list()).entries.map(({resourceId,sha256})=>({resourceId,sha256}));
   const pngBytes=(await c.exportImage({format:'png'})).bytes,png=await digest(pngBytes);
   if(!(await fetch('/browser-png',{method:'POST',body:pngBytes})).ok)throw Error('png upload failed');
   const bytes=await captureProjectBundle(c,before.documentId,'4',project);
   const uploaded=await fetch('/output',{method:'POST',body:bytes});if(!uploaded.ok)throw Error('upload failed');
   return {before:before.objects,objects:state.objects,shape,resources,png};
 } finally {await c.close();}
};
window.comparePixels=async()=>{
 const load=async name=>{const image=await createImageBitmap(await (await fetch(name)).blob());const canvas=new OffscreenCanvas(image.width,image.height);
   const ctx=canvas.getContext('2d');ctx.drawImage(image,0,0);return {width:image.width,height:image.height,pixels:ctx.getImageData(0,0,image.width,image.height).data};};
 const a=await load('/browser-png'),b=await load('/native-png');if(a.width!==b.width||a.height!==b.height)return {sameDimensions:false,a:[a.width,a.height],b:[b.width,b.height]};
 let changed=0,total=0,max=0;for(let i=0;i<a.pixels.length;i++){const d=Math.abs(a.pixels[i]-b.pixels[i]);if(d)changed++;total+=d;max=Math.max(max,d);}
 return {sameDimensions:true,width:a.width,height:a.height,changedChannels:changed,channels:a.pixels.length,meanAbsoluteDifference:total/a.pixels.length,maxDifference:max};
};
window.readManaged=async()=>{
 const source=new Uint8Array(await (await fetch('/managed')).arrayBuffer());
 const host={open:async(options,snapshot)=>createController({mount:document.querySelector('#mount'),documentId:options.documentId,permission:options.permission,restore:{bytes:snapshot,metadata:options.restore}})};
 const {controller:c}=await openProjectBundle(host,source);
 try {const objects=(await c.readState()).objects,resources=(await c.resources.list()).entries.map(({resourceId,sha256})=>({resourceId,sha256}));
   const png=(await c.exportImage({format:'png'})).bytes;await fetch('/browser-png',{method:'POST',body:png});return {objects,resources};
 } finally {await c.close();}
};</script>`;

test('Chrome opens and edits AXMB and Native reopens its full bundle', {skip:(!web||!native||!sample)&&'set W6 web, native and sample paths',timeout:180000}, async()=>{
  let resultBytes,managedBytes,browserPng,nativePngBytes,browser,socket,host,controller,owner;const root=await mkdtemp(path.join(tmpdir(),'axiom-w6-web-'));
  const server=createServer(async(req,res)=>{try {
    const route=new URL(req.url,'http://localhost').pathname;let data;
    if(route==='/') {res.setHeader('content-type','text/html');data=html;}
    else if(route==='/output' && req.method==='POST') {const parts=[];let size=0;for await(const part of req){size+=part.length;if(size>128*1024*1024)throw Error('too large');parts.push(part);}resultBytes=Buffer.concat(parts);data='ok';}
    else if(route==='/browser-png' && req.method==='POST') {const parts=[];for await(const part of req)parts.push(part);browserPng=Buffer.concat(parts);data='ok';}
    else if(route==='/browser-png' && browserPng) {res.setHeader('content-type','image/png');data=browserPng;}
    else if(route==='/native-png' && nativePngBytes) {res.setHeader('content-type','image/png');data=nativePngBytes;}
    else if(route==='/sample') data=await readFile(sample);
    else if(route==='/managed' && managedBytes) data=managedBytes;
    else if(route==='/font') data=await readFile(new URL('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url));
    else if(route==='/font-exc') data=await readFile(new URL('../../assets/fonts/imported/Excalifont/Excalifont-Regular.ttf',import.meta.url));
    else if(route==='/project-bundle.mjs'||route==='/checkpoint.mjs') {res.setHeader('content-type','text/javascript');data=await readFile(new URL('../../sdk/native/node'+route,import.meta.url));}
    else if(route.startsWith('/sdk/')) {const file=path.resolve(web,'.'+route.slice(4));if(!file.startsWith(path.resolve(web)+path.sep))throw Error('invalid path');res.setHeader('content-type',file.endsWith('.wasm')?'application/wasm':'text/javascript');data=await readFile(file);}
    else throw Error('missing');res.end(data);
  }catch {res.writeHead(404);res.end();}});
  try {
    await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
    const launched=await launchChrome(chrome,path.join(root,'profile'));browser=launched.browser;
    const page=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    let sequence=0;const pending=new Map();socket.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    const send=(method,params={})=>new Promise((resolve,reject)=>{const id=++sequence;pending.set(id,{resolve,reject});socket.send(JSON.stringify({id,method,params}));});
    const evaluate=async expression=>{const r=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
    await send('Page.enable');await send('Runtime.enable');await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/`});
    for(let i=0;i<400&&!await evaluate('Boolean(window.run)');i++)await new Promise(r=>setTimeout(r,25));
    assert(await evaluate('Boolean(window.run)'));
    const browserResult=await evaluate('window.run()');assert.equal(browserResult.before,2);assert.equal(browserResult.objects,3);assert(resultBytes);
    host=await createHeadlessHost({library:path.join(native,'lib/axiom.framework/axiom')});controller=(await openProjectBundle(host,resultBytes)).controller;
    assert.equal((await controller.readState()).objects,3);
    const shape=await controller.readShape(browserResult.shape.id);
    assert.deepEqual({...shape,generation:undefined},{...browserResult.shape,generation:undefined});
    assert.deepEqual((await controller.resources.list()).entries.map(({resourceId,sha256})=>({resourceId,sha256})),browserResult.resources);
    nativePngBytes=(await controller.exportImage({format:'png'})).bytes;
    const nativePng=sha(nativePngBytes),pixels=await evaluate('window.comparePixels()');
    assert.equal(pixels.sameDimensions,true);
    assert(pixels.maxDifference<=1 && pixels.changedChannels<=Math.ceil(pixels.channels*0.001),'render exceeds one-level / 0.1% channel tolerance');
    console.log(JSON.stringify({browserPng:browserResult.png,nativePng,identical:browserResult.png===nativePng,pixels}));
    await controller.close();controller=undefined;await host.close();host=undefined;
    const store=path.join(root,'managed-store');await mkdir(store,{mode:0o700});const directory=await realpath(store);
    host=await createHeadlessHost({library:path.join(native,'lib/axiom.framework/axiom'),directory});
    owner=await createExclusiveOwner({host,documentId:'481914a27d4e4ea882028dd146bd0123'});
    await owner.openProject(new Uint8Array(resultBytes));owner.authorize();const lease=await owner.importManaged();
    const basis=await owner.controller.readSceneBasis();await owner.controller.transformObjects({generation:basis.generation,objectIds:[browserResult.shape.id],matrix:[1,0,0,1,12,0]});
    managedBytes=Buffer.from(await owner.readManaged(await owner.saveManaged(lease)));
    nativePngBytes=(await owner.controller.exportImage({format:'png'})).bytes;
    const browserManaged=await evaluate('window.readManaged()');assert.equal(browserManaged.objects,3);assert.deepEqual(browserManaged.resources,browserResult.resources);
    const managedPixels=await evaluate('window.comparePixels()');assert(managedPixels.sameDimensions && managedPixels.maxDifference<=1 && managedPixels.changedChannels<=Math.ceil(managedPixels.channels*0.001));
    console.log(JSON.stringify({managedPixels,managedBytes:managedBytes.length}));
  } finally {
    if(controller)await controller.close();if(owner){await owner.close();host=undefined;}if(host)await host.close().catch(()=>{});
    if(browser)await closeBrowser(browser,socket);socket?.close();await new Promise(resolve=>server.close(resolve));
    await rm(root,{recursive:true,force:true});
  }
});
