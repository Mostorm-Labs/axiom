import test from 'node:test';
import assert from 'node:assert/strict';
import {spawn,execFile} from 'node:child_process';
import {createInterface} from 'node:readline';
import {promisify} from 'node:util';
import {createHash,randomBytes} from 'node:crypto';
import {mkdtemp,mkdir,readFile,realpath,rm,copyFile,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import WebSocket from 'ws';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {launchChrome} from './chrome-probe.mjs';
import {closeBrowser} from '../../../verification/web-test-cleanup.mjs';
import {createHeadlessHost} from '../../../sdk/native/node/controller.mjs';
import {openProjectBundle} from '../../../sdk/native/node/project-bundle.mjs';

const web=process.env.AXIOM_W6_WEB_SDK,native=process.env.AXIOM_W6_NATIVE_SDK,sample=process.env.AXIOM_W6_PROJECT_SAMPLE;
const chrome=process.env.AXIOM_W6_CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const doc='481914a27d4e4ea882028dd146bd0123',digest=b=>createHash('sha256').update(b).digest('hex'),token=()=>randomBytes(32).toString('hex');
const delay=ms=>new Promise(r=>setTimeout(r,ms));
function service() {
  const child=spawn(process.execPath,[fileURLToPath(new URL('../headless/service.mjs',import.meta.url))],{stdio:['pipe','pipe','pipe']});
  const exited=new Promise(resolve=>child.once('exit',(code,signal)=>resolve({code,signal}))),pending=new Map();let id=0,stderr='';
  child.stderr.on('data',b=>{stderr+=b.toString();});
  createInterface({input:child.stdout}).on('line',line=>{const m=JSON.parse(line),p=pending.get(m.id);if(!p)return;pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error)):p.resolve(m.result);});
  const send=(action,args={})=>new Promise((resolve,reject)=>{const n=++id,timer=setTimeout(()=>{pending.delete(n);reject(Error('service timeout '+stderr.slice(-1000)));},120000);pending.set(n,{resolve,reject,timer});child.stdin.write(JSON.stringify({id:n,action,...args})+'\n');});
  return {child,send,exited,get stderr(){return stderr;}};
}
async function rejectUpgrade(url,origin,headers={}) {
  const socket=new WebSocket(url,{...(origin===undefined?{}:{origin}),headers});
  const result=await new Promise(resolve=>{socket.once('unexpected-response',(_req,res)=>{res.resume();resolve(res.statusCode);});socket.once('open',()=>{socket.terminate();resolve(101);});socket.once('error',()=>resolve(0));});
  assert.equal(result,403);
}
async function raw(url,origin) {
  const socket=new WebSocket(url,{origin}),messages=[],waiters=[];
  socket.on('message',b=>{const msg=JSON.parse(b.toString());messages.push(msg);for(const wake of waiters.splice(0))wake();});
  await new Promise((resolve,reject)=>{socket.once('open',resolve);socket.once('error',reject);});
  const next=async predicate=>{for(let n=0;n<2400;n++){const i=messages.findIndex(predicate);if(i>=0)return messages.splice(i,1)[0];await Promise.race([new Promise(r=>waiters.push(r)),delay(25)]);}throw Error('raw timeout');};
  return {socket,send:m=>socket.send(JSON.stringify(m)),next};
}

test('paired loopback Web session hands managed project to Chrome and safely saves it', {skip:(!web||!native||!sample)&&'set W6 SDKs and sample',timeout:360000},async()=>{
  const root=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-managed-web-'))),directory=path.join(root,'store'),projects=path.join(root,'projects');
  await mkdir(directory,{mode:0o700});await mkdir(projects,{mode:0o700});await copyFile(sample,path.join(projects,'source.axiom'));
  const original=await readFile(path.join(projects,'source.axiom')),font=await readFile(new URL('../../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url));
  const board={sessionId:'web-managed',canvasId:'canvas',permissions:['read','write']},clientToken=token();
  const config={origin:'http://127.0.0.1:43219',board,browserToken:token(),peerId:'web-managed-host',clients:[{token:clientToken,targets:[board]}],directory,library:path.join(native,'lib/axiom.framework/axiom'),documentId:doc,projectDirectory:projects};
  let daemon,cleanDaemon,conflictDaemon,mcp,browser,cdp,secondCdp,review,reviewHost,probe;const sockets=[];
  try {
    daemon=service();const gateway=await daemon.send('start',{config});
    await daemon.send('openProjectFile',{name:'source.axiom',resources:[{sha256:'sha256:'+digest(font),bytes:font.toString('base64')}],authorize:true});
    const lease=(await daemon.send('importManaged')).managed;
    const {url}=await daemon.send('startManagedWeb',{sdkDirectory:await realpath(web)}), origin=new URL(url).origin,wsurl=url.replace('http:','ws:')+'session';
    assert.equal((await fetch(url,{headers:{origin:'null'}})).status,403);
    assert.equal((await fetch(url,{headers:{origin:'http://evil.invalid'}})).status,403);
    assert.equal((await fetch(url,{headers:{'sec-fetch-site':'cross-site'}})).status,403);
    assert.equal((await fetch(url+'store/project.axiom')).status,404);
    await rejectUpgrade(wsurl,undefined);await rejectUpgrade(wsurl,'http://evil.invalid');await rejectUpgrade(wsurl,origin,{host:'evil.invalid'});
    probe=await raw(wsurl,origin);sockets.push(probe.socket);probe.send({id:1,action:'pair'});
    const code=(await probe.next(x=>x.event==='pairing')).code;
    probe.send({id:2,action:'approve',code});assert.equal((await probe.next(x=>x.id===2)).error,'NOT_AUTHORIZED');
    probe.send({id:3,action:'open',expected:{},build:{}});assert.equal((await probe.next(x=>x.id===3)).error,'NOT_AUTHORIZED');
    await assert.rejects(daemon.send('webApprove',{code,managedId:'11111111111111111111111111111111',documentId:doc,permissions:['read','write'],ttlSeconds:600}),/MANAGED_IDENTITY_MISMATCH/);
    const expired=new Promise(resolve=>probe.socket.once('close',resolve));
    await daemon.send('webApprove',{code,managedId:lease.managedId,documentId:doc,permissions:['read'],ttlSeconds:2});
    probe.send({id:4,action:'save',expected:{},checkpoint:{}});assert.equal((await probe.next(x=>x.id===4)).error,'WRITE_REQUIRED');
    await Promise.race([expired,delay(10000).then(()=>{throw Error('lease expiry timeout');})]);
    await assert.rejects(daemon.send('webApprove',{code,managedId:lease.managedId,documentId:doc,permissions:['read'],ttlSeconds:2}),/PAIRING_UNAVAILABLE/);
    probe=undefined;
    const launched=await launchChrome(chrome,path.join(root,'profile'));browser=launched.browser;
    const page=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    cdp=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{cdp.onopen=resolve;cdp.onerror=reject;});
    let seq=0;const pending=new Map();cdp.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    const call=(method,params={})=>new Promise((resolve,reject)=>{const id=++seq,timer=setTimeout(()=>reject(Error('CDP timeout')),120000);pending.set(id,{resolve,reject,timer});cdp.send(JSON.stringify({id,method,params}));});
    const evaluate=async expression=>{const r=await call('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
    const wait=async(expression,label,iterations=1200)=>{for(let n=0;n<iterations;n++){if(await evaluate(expression))return;await delay(50);}throw Error('timeout '+label+' '+await evaluate('document.querySelector("#status")?.textContent'));};
    await call('Page.enable');await call('Runtime.enable');
    await call('Page.addScriptToEvaluateOnNewDocument',{source:`(()=>{const send=WebSocket.prototype.send;WebSocket.prototype.send=function(value){if((window.__stale||window.__badBuild) && typeof value==='string'){const m=JSON.parse(value);if(m.action==='open'){if(window.__stale)m.expected.version='1';if(window.__badBuild)m.build.sdkVersion='0.0.0.0';value=JSON.stringify(m)}}return send.call(this,value)}})();`});
    await call('Page.navigate',{url});await wait(`document.querySelector('#pairing-code')?.textContent.match(/^[a-f0-9]{16}$/)`,'pair');
    let pageCode=await evaluate(`document.querySelector('#pairing-code').textContent`);const pairs=(await daemon.send('webPairs')).pairs;
    assert(pairs.some(p=>p.code===pageCode));assert(daemon.stderr.includes(pageCode));assert(await evaluate(`document.querySelector('#open').disabled`));
    // A separate real browser page receives its own unapproved connection.
    const page2=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    secondCdp=new WebSocket(page2.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{secondCdp.onopen=resolve;secondCdp.onerror=reject;});
    let secondSeq=0;const secondPending=new Map();secondCdp.onmessage=e=>{const m=JSON.parse(e.data),p=secondPending.get(m.id);if(p){secondPending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    const call2=(method,params={})=>new Promise((resolve,reject)=>{const id=++secondSeq,timer=setTimeout(()=>reject(Error('second CDP timeout')),120000);secondPending.set(id,{resolve,reject,timer});secondCdp.send(JSON.stringify({id,method,params}));});
    const eval2=async expression=>{const r=await call2('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
    const wait2=async(expression,label)=>{for(let n=0;n<1600;n++){if(await eval2(expression))return;await delay(50);}throw Error('second page timeout '+label+' '+await eval2('document.querySelector("#status")?.textContent'));};
    await call2('Page.enable');await call2('Runtime.enable');await call2('Page.navigate',{url});
    await wait2(`document.querySelector('#pairing-code')?.textContent.match(/^[a-f0-9]{16}$/)`,'pair');
    const page2Code=await eval2(`document.querySelector('#pairing-code').textContent`);assert.notEqual(page2Code,pageCode);
    assert(await eval2(`document.querySelector('#open').disabled`));
    await daemon.send('webApprove',{code:page2Code,managedId:lease.managedId,documentId:doc,permissions:['read'],ttlSeconds:600});
    await wait2(`!document.querySelector('#open').disabled`,'read-only approve');await eval2(`document.querySelector('#open').click()`);
    await wait2(`document.querySelector('#status').textContent==='已打开，只读。'`,'read-only open');
    assert.equal(await eval2(`document.querySelector('#object-count').textContent`),'2');
    assert(await eval2(`document.querySelector('#save').disabled && document.querySelector('#add-shape').disabled`));
    await eval2(`document.querySelector('#return').click()`);await wait2(`document.querySelector('#status').textContent==='已交还只读视图。'`,'return');
    await call2('Page.reload');await wait2(`document.querySelector('#pairing-code')?.textContent.match(/^[a-f0-9]{16}$/) && document.querySelector('#pairing-code').textContent!==${JSON.stringify(page2Code)}`,'refresh pair');
    const refreshedCode=await eval2(`document.querySelector('#pairing-code').textContent`);assert(await eval2(`document.querySelector('#open').disabled`));
    await daemon.send('webRevoke',{code:refreshedCode});assert.equal((await daemon.send('status')).mode,'headless');
    await assert.rejects(daemon.send('webApprove',{code:page2Code,managedId:lease.managedId,documentId:doc,permissions:['read'],ttlSeconds:600}),/PAIRING_UNAVAILABLE/);
    const second=await raw(wsurl,origin);sockets.push(second.socket);second.send({id:1,action:'pair'});const secondCode=(await second.next(x=>x.event==='pairing')).code;assert.notEqual(secondCode,pageCode);
    await daemon.send('webApprove',{code:pageCode,managedId:lease.managedId,documentId:doc,permissions:['read','write'],ttlSeconds:600});
    await assert.rejects(daemon.send('webApprove',{code:pageCode,managedId:lease.managedId,documentId:doc,permissions:['read','write'],ttlSeconds:600}),/PAIRING_UNAVAILABLE/);
    await assert.rejects(daemon.send('webApprove',{code:secondCode,managedId:lease.managedId,documentId:doc,permissions:['read','write'],ttlSeconds:600}),/PAIRING_UNAVAILABLE/);
    second.send({id:2,action:'open',expected:{},build:{}});assert.equal((await second.next(x=>x.id===2)).error,'NOT_AUTHORIZED');
    await wait(`!document.querySelector('#open').disabled`,'approve');
    await evaluate(`window.__badBuild=true;document.querySelector('#open').click()`);await wait(`document.querySelector('#status').textContent==='SDK_INCOMPATIBLE'`,'incompatible');
    assert.equal((await daemon.send('status')).mode,'headless');assert.deepEqual(await readFile(path.join(projects,'source.axiom')),original);
    await evaluate(`window.__badBuild=false;document.querySelector('#open').click()`);
    await wait(`document.querySelector('#status').textContent==='已打开，可编辑。'`,'open');
    assert.equal(await evaluate(`document.querySelector('#object-count').textContent`),'2');
    const resourceText=await evaluate(`document.querySelector('#resources').textContent`);assert(resourceText.includes('1:') && resourceText.includes('2:') && resourceText.includes('sha256:'));
    await evaluate(`document.querySelector('#add-shape').click()`);await wait(`document.querySelector('#object-count').textContent==='3' && !document.querySelector('#save').disabled`,'edit');
    await evaluate(`document.querySelector('#move-image').click()`);await wait(`document.querySelector('#status').textContent==='已编辑，尚未保存。' && !document.querySelector('#save').disabled`,'move');
    await evaluate(`document.querySelector('#sticky-text').value='W6 managed note';document.querySelector('#edit-sticky').click()`);
    await wait(`document.querySelector('#status').textContent==='已编辑，尚未保存。' && !document.querySelector('#save').disabled`,'sticky');
    const expectedObjects=Number(await evaluate(`document.querySelector('#object-count').textContent`));
    const editedResources=await evaluate(`document.querySelector('#resources').textContent`);
    await evaluate(`document.querySelector('#preview-bounds').value='0,0,600,400';document.querySelector('#preview').click()`);await wait(`!document.querySelector('#preview-image').hidden`,'preview');
    await evaluate(`document.querySelector('#save').click()`);await wait(`document.querySelector('#status').textContent==='已保存并交还。'`,'saved',2400);
    let saved=(await daemon.send('managedLease')).managed;assert.notEqual(saved.sha256,lease.sha256);
    let bytes=Buffer.from((await daemon.send('readManaged',{managed:saved})).project,'base64');assert.deepEqual(await readFile(path.join(projects,'source.axiom')),original);
    const cleanBytes=Buffer.from(bytes),cleanDirectory=path.join(root,'clean-recovery');await mkdir(cleanDirectory,{mode:0o700});
    await copyFile(path.join(directory,'checkpoint.json'),path.join(cleanDirectory,'checkpoint.json'));
    await copyFile(path.join(directory,'project.axiom'),path.join(cleanDirectory,'project.axiom'));
    const conflictDirectory=path.join(root,'conflict');await mkdir(conflictDirectory,{mode:0o700});
    if(process.env.AXIOM_W6_CLI) {
      const helper=fileURLToPath(new URL('../../../tools/axiom-cli/project.mjs',import.meta.url));
      const inspected=JSON.parse((await promisify(execFile)(process.env.AXIOM_W6_CLI,['project','managed-inspect','--store',cleanDirectory,'--library',config.library,'--document',doc],{env:{...process.env,AXIOM_CLI_PROJECT_HELPER:helper}})).stdout);
      assert.equal(inspected.index,null);assert.equal(inspected.indexStatus,'unsupported');assert(inspected.visibleIndex.objects.some(o=>o.kind==='image'));
    }
    reviewHost=await createHeadlessHost({library:config.library});review=(await openProjectBundle(reviewHost,new Uint8Array(bytes))).controller;
    assert.equal((await review.readState()).objects,expectedObjects);const resources=(await review.resources.list()).entries;assert(resources.length>=3);
    const textObjects=(await review.queryObjects()).objects.filter(o=>o.kind==='text');
    const texts=await Promise.all(textObjects.map(o=>review.readTextObject(o.objectId)));assert(texts.some(t=>t.content==='W6 managed note'));
    assert(resources.every(r=>editedResources.includes(`${r.kind}:${r.resourceId}:${r.sha256}`)));
    const nativePng=(await review.exportImage({format:'png',bounds:[0,0,600,400]})).bytes;
    const nativeBase64=Buffer.from(nativePng).toString('base64');
    const pixels=await evaluate(`(async()=>{const img=document.querySelector('#preview-image');await img.decode();const raw=atob(${JSON.stringify(nativeBase64)}),data=Uint8Array.from(raw,c=>c.charCodeAt(0)),native=await createImageBitmap(new Blob([data],{type:'image/png'}));const load=(b,w,h)=>{const c=new OffscreenCanvas(w,h),x=c.getContext('2d');x.drawImage(b,0,0);return {w,h,p:x.getImageData(0,0,w,h).data}};const a=load(img,img.naturalWidth,img.naturalHeight),b=load(native,native.width,native.height),w=Math.min(a.w,b.w),h=Math.min(a.h,b.h);let changed=0,max=0;for(let y=0;y<h;y++)for(let x=0;x<w*4;x++){const d=Math.abs(a.p[y*a.w*4+x]-b.p[y*b.w*4+x]);if(d)changed++;max=Math.max(max,d)}return {browser:[a.w,a.h],native:[b.w,b.h],changed,max,total:w*h*4}})()`);
    assert(Math.abs(pixels.browser[0]-pixels.native[0])<=2 && Math.abs(pixels.browser[1]-pixels.native[1])<=2 && pixels.max<=1 && pixels.changed<=Math.ceil(pixels.total*.001),JSON.stringify(pixels));
    // The project now has a nested rich-text child. The SDK's root index is
    // unavailable, but MCP must still give an honest basis and edit an ID
    // obtained from the authorized full document.
    const image=(await review.queryObjects({kinds:['image']})).objects[0];
    await daemon.send('authorize');let target;
    for(let i=0;i<400;i++){const state=await daemon.send('status');if(state.agent==='connected'){target=state.target;break;}await delay(25);}assert(target);
    mcp=new Client({name:'w6-managed-web-cross-end',version:'1'});
    await mcp.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}}));
    const tool=async(name,args)=>{const result=await mcp.callTool({name,arguments:args});assert(!result.isError,JSON.stringify(result));return JSON.parse(result.content[0].text);};
    let basis=await tool('live_project_basis',{target});assert.equal(basis.index,null);assert.equal(basis.indexStatus,'unsupported');
    const visibleImage=basis.visibleIndex.objects.find(o=>o.kind==='image');assert.equal(visibleImage.objectId,image.objectId);
    assert.equal((await tool('live_project_transform',{target,basis:basis.basis,transform:{objectIds:[visibleImage.objectId],matrix:[1,0,0,1,3,0]}})).changed,true);
    const mcpManaged=await tool('live_managed_info',{target});basis=await tool('live_project_basis',{target});
    await tool('live_managed_save',{target,basis:basis.basis,managed:mcpManaged});await mcp.close();mcp=undefined;
    saved=(await daemon.send('managedLease')).managed;bytes=Buffer.from((await daemon.send('readManaged',{managed:saved})).project,'base64');
    await review.close();await reviewHost.close();review=undefined;reviewHost=await createHeadlessHost({library:config.library});review=(await openProjectBundle(reviewHost,new Uint8Array(bytes))).controller;
    assert.equal((await review.queryObjects({kinds:['image']})).objects[0].transform[4],image.transform[4]+3);
    await evaluate(`document.querySelector('#open').click()`);await wait(`document.querySelector('#status').textContent==='VERSION_CONFLICT'`,'stale');
    assert.equal((await daemon.send('status')).mode,'headless');assert.deepEqual(Buffer.from((await daemon.send('readManaged',{managed:saved})).project,'base64'),bytes);
    const oldPageCode=pageCode;await daemon.send('webRevoke',{code:pageCode});await call('Page.reload');
    await wait(`document.querySelector('#pairing-code')?.textContent.match(/^[a-f0-9]{16}$/) && document.querySelector('#pairing-code').textContent!==${JSON.stringify(oldPageCode)}`,'writer repair');
    pageCode=await evaluate(`document.querySelector('#pairing-code').textContent`);
    await daemon.send('webApprove',{code:pageCode,managedId:lease.managedId,documentId:doc,permissions:['read','write'],ttlSeconds:600});
    await wait(`!document.querySelector('#open').disabled`,'writer reapproval');await evaluate(`document.querySelector('#open').click()`);await wait(`document.querySelector('#status').textContent==='已打开，可编辑。'`,'reopen',2400);
    assert.equal(Number(await evaluate(`document.querySelector('#object-count').textContent`)),expectedObjects);
    await evaluate(`document.querySelector('#sticky-text').value='W6 受管便签';document.querySelector('#edit-sticky').click()`);
    await wait(`!document.querySelector('#edit-sticky').disabled && (document.querySelector('#status').dataset.error==='true' || document.querySelector('#status').textContent==='已编辑，尚未保存。')`,'CJK edit');
    console.log('CJK edit status:',await evaluate(`document.querySelector('#status').textContent`));
    assert.notEqual(await evaluate(`document.querySelector('#status').dataset.error`),'true');
      await evaluate(`document.querySelector('#save').click()`);await wait(`document.querySelector('#status').textContent==='已保存并交还。'`,'CJK save',2400);
      saved=(await daemon.send('managedLease')).managed;bytes=Buffer.from((await daemon.send('readManaged',{managed:saved})).project,'base64');
      await review.close();await reviewHost.close();review=undefined;reviewHost=await createHeadlessHost({library:config.library});review=(await openProjectBundle(reviewHost,new Uint8Array(bytes))).controller;
      const cjkObjects=(await review.queryObjects()).objects.filter(o=>o.kind==='text');
      const cjkTexts=await Promise.all(cjkObjects.map(o=>review.readTextObject(o.objectId)));assert(cjkTexts.some(t=>t.content==='W6 受管便签'));
      await evaluate(`document.querySelector('#open').click()`);await wait(`document.querySelector('#status').textContent==='已打开，可编辑。'`,'CJK reopen',2400);
    await daemon.send('webRevoke',{code:pageCode});await wait(`document.querySelector('#open').disabled && document.querySelector('#save').disabled`,'revoked');
    const after=await daemon.send('status');assert.equal(after.mode,'browser');assert.equal(after.webRecoveryRequired,true);
    await assert.rejects(daemon.send('takeFromBrowser',{checkpoint:{}}),/WEB_RECOVERY_REQUIRED/);
    assert.deepEqual(await readFile(path.join(directory,'project.axiom')),bytes);assert.deepEqual(await readFile(path.join(projects,'source.axiom')),original);
    // A lost writer cannot be replaced, but a fresh operator-approved,
    // read-only connection can inspect the actual file without clearing W5's
    // browser marker or replaying the uncertain write.
    await call2('Page.reload');await wait2(`document.querySelector('#pairing-code')?.textContent.match(/^[a-f0-9]{16}$/) && document.querySelector('#pairing-code').textContent!==${JSON.stringify(refreshedCode)}`,'recovery pair');
    const recoveryCode=await eval2(`document.querySelector('#pairing-code').textContent`);assert.notEqual(recoveryCode,refreshedCode);
    await assert.rejects(daemon.send('webApprove',{code:recoveryCode,managedId:lease.managedId,documentId:doc,permissions:['read','write'],ttlSeconds:600}),/WEB_RECOVERY_REQUIRED/);
    await daemon.send('webApprove',{code:recoveryCode,managedId:lease.managedId,documentId:doc,permissions:['read'],ttlSeconds:600});
    await wait2(`!document.querySelector('#open').disabled`,'recovery approval');await eval2(`document.querySelector('#open').click()`);
    await wait2(`document.querySelector('#status').textContent==='已打开，只读（待恢复核对）。'`,'recovery readback');
    assert.equal(Number(await eval2(`document.querySelector('#object-count').textContent`)),expectedObjects);
    assert(await eval2(`document.querySelector('#save').disabled && document.querySelector('#add-shape').disabled`));
    await eval2(`document.querySelector('#return').click()`);await wait2(`document.querySelector('#status').textContent==='已交还只读视图。'`,'recovery return');
    assert.equal((await daemon.send('status')).webRecoveryRequired,true);assert.deepEqual(await readFile(path.join(directory,'project.axiom')),bytes);
    await daemon.send('stop');assert.equal((await daemon.exited).code,0);daemon=undefined;
    const denied=service();await assert.rejects(denied.send('start',{config}),/RECOVERY_REQUIRED/);await denied.exited;
    daemon=service();const restart=await daemon.send('start',{config:{...config,recoveryReadOnly:true,autoAuthorize:true}});
    assert.equal(restart.mode,'blocked');assert.equal((await daemon.send('status')).authorized,false);
    const recovered=await daemon.send('startManagedWeb',{sdkDirectory:await realpath(web),recoveryOnly:true});
    await call2('Page.navigate',{url:recovered.url});await wait2(`location.href===${JSON.stringify(recovered.url)} && document.querySelector('#pairing-code')?.textContent.match(/^[a-f0-9]{16}$/)`,'restart pair');
    const restartCode=await eval2(`document.querySelector('#pairing-code').textContent`);
    await assert.rejects(daemon.send('webApprove',{code:restartCode,managedId:lease.managedId,documentId:doc,permissions:['read','write'],ttlSeconds:600}),/WEB_RECOVERY_REQUIRED/);
    await daemon.send('webApprove',{code:restartCode,managedId:lease.managedId,documentId:doc,permissions:['read'],ttlSeconds:600});
    await wait2(`!document.querySelector('#open').disabled`,'restart approval');await eval2(`document.querySelector('#open').click()`);
    await wait2(`document.querySelector('#status').textContent==='已打开，只读（待恢复核对）。'`,'restart readback');
    assert.equal(Number(await eval2(`document.querySelector('#object-count').textContent`)),expectedObjects);
    assert.equal((await daemon.send('status')).mode,'blocked');assert.deepEqual(await readFile(path.join(directory,'project.axiom')),bytes);
    // A clean checkpoint can still follow an unanswered save. Explicit
    // recovery-only startup must suppress auto-authorization in that case.
    cleanDaemon=service();const clean=await cleanDaemon.send('start',{config:{...config,directory:cleanDirectory,recoveryReadOnly:true,autoAuthorize:true}});
    assert.equal(clean.mode,'stored');assert.equal((await cleanDaemon.send('status')).authorized,false);
    await assert.rejects(cleanDaemon.send('authorize'),/RECOVERY_REQUIRED/);
    const cleanWeb=await cleanDaemon.send('startManagedWeb',{sdkDirectory:await realpath(web),recoveryOnly:true});
    const cleanClient=await raw(cleanWeb.url.replace('http:','ws:')+'session',new URL(cleanWeb.url).origin);sockets.push(cleanClient.socket);
    cleanClient.send({id:1,action:'pair'});const cleanCode=(await cleanClient.next(x=>x.event==='pairing')).code;
    await cleanDaemon.send('webApprove',{code:cleanCode,managedId:lease.managedId,documentId:doc,permissions:['read'],ttlSeconds:600});
    const cleanManaged=(await cleanClient.next(x=>x.event==='approved')).managed;
    // PR installs deliberately have no development manifest. Ask the independent
    // Native reader for the identity of the actual framework under test.
    const {sdkVersion,apiVersion,sourceRevision,dirty}=await review.readBuildInfo();
    assert.equal(apiVersion,1);
    const build={sdkVersion,apiVersion,sourceRevision,dirty};
    const manifest=await readFile(path.join(native,'native-manifest.json'),'utf8').then(JSON.parse,error=>{
      if(error.code!=='ENOENT')throw error;
    });
    if(manifest!==undefined)assert.deepEqual(build,{
      sdkVersion:manifest.sdk_version,apiVersion:1,sourceRevision:manifest.source_revision,dirty:manifest.dirty,
    });
    cleanClient.send({id:2,action:'open',expected:cleanManaged,build});
    const readback=await cleanClient.next(x=>x.id===2);assert.equal(readback.result.recovery,true);assert.deepEqual(Buffer.from(readback.result.project,'base64'),cleanBytes);
    assert.equal((await cleanDaemon.send('status')).authorized,false);
    // An out-of-band update during an actual browser edit must not be
    // overwritten, even though it violates the managed writer protocol.
    conflictDaemon=service();const webOnly=await conflictDaemon.send('start',{config:{webOnly:true,directory:conflictDirectory,library:config.library,documentId:doc,projectDirectory:projects}});
    assert.equal(webOnly.port,null);assert.equal(webOnly.mode,'empty');
    await conflictDaemon.send('openProjectFile',{name:'source.axiom',resources:[{sha256:'sha256:'+digest(font),bytes:font.toString('base64')}],authorize:true});
    const conflictLease=(await conflictDaemon.send('importManaged')).managed;
    const conflictWeb=await conflictDaemon.send('startManagedWeb',{sdkDirectory:await realpath(web)});
    await call2('Page.navigate',{url:conflictWeb.url});await wait2(`location.href===${JSON.stringify(conflictWeb.url)} && document.querySelector('#pairing-code')?.textContent.match(/^[a-f0-9]{16}$/)`,'conflict pair');
    const conflictCode=await eval2(`document.querySelector('#pairing-code').textContent`);
    await conflictDaemon.send('webApprove',{code:conflictCode,managedId:conflictLease.managedId,documentId:doc,permissions:['read','write'],ttlSeconds:600});
    await wait2(`!document.querySelector('#open').disabled`,'conflict approval');await eval2(`document.querySelector('#open').click()`);
    await wait2(`document.querySelector('#status').textContent==='已打开，可编辑。'`,'conflict open');
    await eval2(`document.querySelector('#add-shape').click()`);await wait2(`document.querySelector('#status').textContent==='已编辑，尚未保存。' && !document.querySelector('#save').disabled`,'conflict edit');
    const outside=Buffer.from('external update must be preserved');await writeFile(path.join(conflictDirectory,'project.axiom'),outside);
    await eval2(`document.querySelector('#save').click()`);
    await wait2(`document.querySelector('#status').textContent.includes('外部更新') || document.querySelector('#status').textContent.includes('连接已断开')`,'conflict result');
    assert.deepEqual(await readFile(path.join(conflictDirectory,'project.axiom')),outside);assert.deepEqual(await readFile(path.join(projects,'source.axiom')),original);
    assert.equal((await conflictDaemon.send('status')).webRecoveryRequired,true);
    console.log(JSON.stringify({browser:'Chrome',managed:lease.managedId,resources:resources.map(({kind,sha256})=>({kind,sha256})),pixels}));
  } finally {
    for(const socket of sockets)socket.terminate();if(review)await review.close();if(reviewHost)await reviewHost.close().catch(()=>{});
    await mcp?.close();secondCdp?.close();if(browser)await closeBrowser(browser,cdp);cdp?.close();for(const instance of [daemon,cleanDaemon,conflictDaemon])if(instance){try{await instance.send('stop');}catch{instance.child.kill();}await instance.exited;}await rm(root,{recursive:true,force:true,maxRetries:30,retryDelay:250});
  }
});
