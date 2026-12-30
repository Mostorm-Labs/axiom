import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {randomBytes,createHash} from 'node:crypto';
import {mkdtemp,readFile,realpath,rm,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {launchChrome} from './chrome-probe.mjs';
import {closeBrowser} from '../../../verification/web-test-cleanup.mjs';
import {SDK_VERSION} from '../../../sdk/api/axiom.mjs';

const stage=process.env.AXIOM_W5_BROWSER_STAGE || '';
const web=process.env.AXIOM_W5_WEB_SDK, native=process.env.AXIOM_W5_NATIVE_SDK;
const packetPath=process.env.AXIOM_W5_BROWSER_PACKET;
const inPath=process.env.AXIOM_W5_BROWSER_IN, outPath=process.env.AXIOM_W5_BROWSER_OUT;
const chrome=process.env.AXIOM_W5_CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const versionMeta=JSON.parse(await readFile(new URL('../../../sdk/version.json',import.meta.url),'utf8'));
const expectedSdkVersion=`${versionMeta.version}.${versionMeta.buildNumber}`;
assert.equal(SDK_VERSION,expectedSdkVersion);
const documentId='1234567890abcdef1234567890abcdef';
const board={sessionId:'w5-browser',canvasId:'w5-canvas',permissions:['read','write']};
const token=()=>randomBytes(32).toString('hex');
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const result=r=>{if(r.isError) throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};
const sha256=bytes=>createHash('sha256').update(bytes).digest('hex');
function service() {
  const child=spawn(process.execPath,[fileURLToPath(new URL('../headless/service.mjs',import.meta.url))],{stdio:['pipe','pipe','pipe']});
  const exited=new Promise(resolve=>child.once('exit',(code,signal)=>resolve({code,signal})));
  const pending=new Map();let next=0,stderr='';child.stderr.on('data',chunk=>{stderr+=chunk.toString().slice(0,2048);});
  createInterface({input:child.stdout}).on('line',line=>{const value=JSON.parse(line),p=pending.get(value.id);if(!p)return;pending.delete(value.id);clearTimeout(p.timer);value.error?p.reject(Error(value.error)):p.resolve(value.result);});
  const send=(action,fields={})=>new Promise((resolve,reject)=>{const id=++next,timer=setTimeout(()=>{pending.delete(id);reject(Error('service timeout '+stderr));},15000);pending.set(id,{resolve,reject,timer});child.stdin.write(JSON.stringify({id,action,...fields})+'\n');});
  return {child,send,exited};
}
const shape={id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,
  style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};
const html=`<!doctype html><div id="mount" style="width:600px;height:400px"></div><script type="module">
import {createController,createWebCommandClient} from '/sdk/axiom.mjs';
import {createLiveAgent} from '/agent.mjs';
import {captureCheckpoint} from '/checkpoint.mjs';
const documentId=${JSON.stringify(documentId)};let controller,agent,allowed=true,hold=false,committed=false,writes=0;
const decode=s=>Uint8Array.from(atob(s),c=>c.charCodeAt(0));
window.w5={
 async open(checkpoint){
   const restore=checkpoint?{bytes:decode(checkpoint.snapshot),metadata:checkpoint.restore}:undefined;
   controller=await createController({mount:document.getElementById('mount'),documentId,permission:'localSingleUser',...(restore?{restore}:{})});
   if(checkpoint){const catalog=await controller.resources.list();if(catalog.entries.length!==checkpoint.resources.length)throw Error('resource count');
     for(const entry of catalog.entries){const item=checkpoint.resources.find(r=>r.id===entry.resourceId);if(!item||item.sha256!==entry.sha256||!entry.token)throw Error('resource mismatch');await controller.resources.publish(entry.token,decode(item.bytes));}}
   return controller.readBuildInfo();
 },
 async importFont(){const r=await fetch('/font');if(!r.ok)throw Error('font');return controller.text.importFont(new Uint8Array(await r.arrayBuffer()));},
 async start(url,token){const wrapped={readBuildInfo:()=>controller.readBuildInfo(),exportSceneJson:()=>controller.exportSceneJson(),exportImage:o=>controller.exportImage(o),importSceneJson:(...a)=>controller.importSceneJson(...a),applyScenePatchAtomic:(...a)=>controller.applyScenePatchAtomic(...a),async applyScenePatch(...a){writes++;const value=await controller.applyScenePatch(...a);if(hold){hold=false;committed=true;await new Promise(()=>{});}return value;}};
   agent=createLiveAgent({controller:wrapped,commands:createWebCommandClient(),sessionId:${JSON.stringify(board.sessionId)},canvasId:${JSON.stringify(board.canvasId)},authorize:()=>allowed,reconnectDelay:100});agent.start({url,token,gateway:true});},
 holdNext(){hold=true;committed=false}, committed(){return committed}, writes(){return writes},
 state(){return agent?.state}, read(){return controller.exportSceneJson()},
 async resources(){const catalog=await controller.resources.list(),out=[];for(const e of catalog.entries){if(!e.token)throw Error('missing token');const b=await controller.resources.readBytes(e.token);const hash=await crypto.subtle.digest('SHA-256',b);out.push({id:e.resourceId,sha256:'sha256:'+Array.from(new Uint8Array(hash),x=>x.toString(16).padStart(2,'0')).join('')});}return out;},
 async closeAndCapture(revision){allowed=false;agent?.stop();document.getElementById('mount').inert=true;await controller.multi.setPermission('contextUnavailable');const checkpoint=await captureCheckpoint(controller,documentId,revision);await controller.close();return checkpoint;},
 async oldRejected(){try{await controller.exportSceneJson();return false}catch{return true}},
 async staleRejected(basis){try{await controller.applyScenePatch([],{basis});return false}catch{return true}},
};
</script>`;

const stageSkip=()=>{
  if(stage==='')return (!web||!native)&&'set AXIOM_W5_WEB_SDK and AXIOM_W5_NATIVE_SDK';
  if(stage==='capture')return (!web||!packetPath)&&'set AXIOM_W5_WEB_SDK and AXIOM_W5_BROWSER_PACKET';
  if(stage==='native')return (!web||!native||!inPath||!outPath)&&'set AXIOM_W5_WEB_SDK, AXIOM_W5_NATIVE_SDK, AXIOM_W5_BROWSER_IN and AXIOM_W5_BROWSER_OUT';
  if(stage==='reopen')return (!web||!outPath)&&'set AXIOM_W5_WEB_SDK and AXIOM_W5_BROWSER_OUT';
  return false;
};

test('real Chrome hands off to MCP Headless and reopens full checkpoint', {skip:stageSkip(),timeout:180000}, async()=>{
  assert(['','capture','native','reopen'].includes(stage),'INVALID_BROWSER_STAGE');
  assert(path.isAbsolute(web));
  if(stage===''||stage==='native')assert(path.isAbsolute(native));
  if(stage==='capture')assert(path.isAbsolute(packetPath));
  if(stage==='native')assert(path.isAbsolute(inPath)&&path.isAbsolute(outPath));
  if(stage==='reopen')assert(path.isAbsolute(outPath));
  const root=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-browser-'))),directory=path.join(root,'store');
  const {mkdir}=await import('node:fs/promises');await mkdir(directory,{mode:0o700});
  const browserToken=token(),clientToken=token(),peerToken=token(),readToken=token();
  let browser,socket,server,gateway,directGateway,client,peer,readonly,daemon,origin;
  const http=createServer(async(req,res)=>{try{
    const p=new URL(req.url,'http://localhost').pathname;let data;
    if(p==='/'){res.setHeader('content-type','text/html');data=html;}
    else if(p==='/agent.mjs'){res.setHeader('content-type','text/javascript');data=await readFile(new URL('../../axiom-live/index.mjs',import.meta.url));}
    else if(p==='/checkpoint.mjs'){res.setHeader('content-type','text/javascript');data=await readFile(new URL('../../../sdk/native/node/checkpoint.mjs',import.meta.url));}
    else if(p==='/font'){data=await readFile(new URL('../../../assets/fonts/imported/Excalifont/Excalifont-Regular.ttf',import.meta.url));}
    else if(p.startsWith('/sdk/')){const file=path.resolve(web,'.'+p.slice(4));if(!file.startsWith(path.resolve(web)+path.sep))throw Error();res.setHeader('content-type',file.endsWith('.wasm')?'application/wasm':'text/javascript');data=await readFile(file);}
    else throw Error();res.end(data);
  }catch{res.writeHead(404);res.end();}});
  const call=(c,name,args={})=>c.callTool({name,arguments:args});
  let send,evaluate,sequence=0,pending;
  const launch=async()=>{
    const launched=await launchChrome(chrome,path.join(root,'profile-'+randomBytes(4).toString('hex')),[]);browser=launched.browser;
    const page=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    pending=new Map();socket.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    send=(method,params={})=>new Promise((resolve,reject)=>{const id=++sequence,timer=setTimeout(()=>{pending.delete(id);reject(Error('CDP timeout'));},90000);pending.set(id,{resolve,reject,timer});socket.send(JSON.stringify({id,method,params}));});
    evaluate=async expression=>{const r=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
    await send('Page.enable');await send('Runtime.enable');await send('Page.navigate',{url:origin});
    for(let n=0;n<400&&!await evaluate('Boolean(window.w5)');n++)await delay(25);
    assert(await evaluate('Boolean(window.w5)'));
  };
  const shutdownBrowser=async()=>{await closeBrowser(browser,socket);socket?.close();browser=socket=undefined;};
  const connect=async credential=>{const c=new Client({name:'w5-real-browser',version:'1'});await c.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${credential}`}}}));return c;};
  const stopGateway=async()=>{await client?.close();await peer?.close();await readonly?.close();client=peer=readonly=undefined;if(directGateway){await directGateway.close();directGateway=undefined;}if(daemon){try{await daemon.send('stop');}catch{daemon.child.kill();}await daemon.exited;daemon=undefined;}gateway=undefined;};
  const waitAgent=async()=>{for(let n=0;n<200;n++){const state=await daemon.send('status');if(state.agent==='connected')return state.target;await delay(25);}throw Error('Agent did not connect');};
  const wasmSha256=sha256(await readFile(path.join(web,'axiom.wasm')));
  const verifyReviewedEnv=nativeRevision=>{
    assert.equal(process.env.GITHUB_WORKFLOW_REF,'Mostorm-Labs/axiom/.github/workflows/pr-apple-local.yml@refs/heads/main');
    assert.equal(process.env.AXIOM_PR_APPLE_BUILD,'1');
    assert.equal(process.env.GITHUB_RUN_ATTEMPT,'1');
    const bundle=JSON.parse(process.env.BUNDLE_IDENTITY);
    assert.equal(String(bundle.child),process.env.GITHUB_RUN_ID);
    assert.equal(bundle.merge,nativeRevision);
    assert.equal(bundle.attempt,1);
    assert.notEqual(bundle.parent,bundle.child);
    assert.ok(bundle.roles.includes('w5-browser')&&bundle.roles.includes('macos-arm64'));
    assert.equal(process.env.WEB_RECEIPT.split(':').slice(0,3).join(':'),[bundle.parent,nativeRevision,1].join(':'));
    return bundle;
  };
  try {
    if(stage==='reopen'){
      const handoff=JSON.parse(await readFile(outPath,'utf8'));
      assert.equal(handoff.format,'axiom-w5-browser-native-v1');
      assert.equal(handoff.wasmSha256,wasmSha256);
      assert.equal(handoff.webReceipt,process.env.WEB_RECEIPT);
      assert.match(handoff.merge,/^[0-9a-f]{40}$/);
      assert.equal(handoff.merge,process.env.GITHUB_SHA);
      assert.equal(handoff.nativeBuild.sourceRevision,handoff.merge);
      assert.equal(handoff.nativeBuild.dirty,false);
      await new Promise(resolve=>http.listen(0,'127.0.0.1',resolve));server=http;origin=`http://127.0.0.1:${http.address().port}`;
      await launch();
      const reopenedBuild=await evaluate(`window.w5.open(${JSON.stringify(handoff.checkpoint)})`);
      assert.equal(reopenedBuild.sdkVersion,'2.12.1.0');assert.equal(reopenedBuild.sdkVersion,expectedSdkVersion);
      assert.deepEqual((await evaluate('window.w5.read()')).scene,handoff.scene);
      assert.deepEqual(await evaluate('window.w5.resources()'),handoff.originalResources);
      assert(await evaluate(`window.w5.staleRejected(${JSON.stringify(handoff.oldBasis)})`));
      for(const key of ['sourceRevision','sdkVersion','apiVersion','dirty']){
        assert.equal(handoff.nativeBuild[key],handoff.webBuild[key]);
        assert.equal(handoff.nativeBuild[key],reopenedBuild[key]);
      }
      console.log(JSON.stringify({stage:'reopen',sdk:reopenedBuild.sdkVersion,webRevision:reopenedBuild.sourceRevision,wasmSha256,native:handoff.merge,resource:handoff.originalResources[0].sha256}));
      return;
    }
    if(stage==='capture'){
      const {startLoopbackGateway}=await import('../dist/gateway.js');
      await new Promise(resolve=>http.listen(0,'127.0.0.1',resolve));server=http;origin=`http://127.0.0.1:${http.address().port}`;
      directGateway=await startLoopbackGateway({origin,browsers:[{...board,token:browserToken,peerId:'device-a'}],clients:[{token:clientToken,targets:[board]}]});
      gateway=directGateway;
      await launch();const webBuild=await evaluate('window.w5.open()');assert.equal(webBuild.sdkVersion,'2.12.1.0');assert.equal(webBuild.sdkVersion,expectedSdkVersion);
      if(process.env.AXIOM_W5_PR_NATIVE_REVISION!==undefined){
        assert.match(process.env.AXIOM_W5_PR_NATIVE_REVISION,/^[0-9a-f]{40}$/);
        assert.equal(webBuild.sourceRevision,process.env.AXIOM_W5_PR_NATIVE_REVISION);
        assert.equal(webBuild.dirty,false);
      }
      await evaluate('window.w5.importFont()');
      await evaluate(`window.w5.start(${JSON.stringify(`ws://127.0.0.1:${gateway.port}/agent`)},${JSON.stringify(browserToken)})`);
      for(let n=0;n<200&&await evaluate('window.w5.state()')!=='connected';n++)await delay(25);
      assert.equal(await evaluate('window.w5.state()'),'connected');client=await connect(clientToken);
      const target=result(await call(client,'live_targets'))[0];let read=result(await call(client,'live_read',{target}));
      assert.equal(result(await call(client,'live_import',{target,basis:read.basis,scene:{version:1,objects:[shape]}})).status,'applied');
      const originalResources=await evaluate('window.w5.resources()');assert.equal(originalResources.length,1);
      read=result(await call(client,'live_read',{target}));const original=read.scene.objects[0],preHandoff={...original,transform:[1,0,0,1,40,30]};
      await evaluate('window.w5.holdNext()');const browserWrite=call(client,'live_patch',{target,basis:read.basis,changes:[{action:'update',before:original,after:preHandoff}]});
      for(let n=0;n<200&&!await evaluate('window.w5.committed()');n++)await delay(25);assert(await evaluate('window.w5.committed()'));
      assert.equal(await evaluate('window.w5.writes()'),1);
      const firstCheckpoint=await evaluate(`window.w5.closeAndCapture("1")`);assert(await evaluate('window.w5.oldRejected()'));
      const unknownBrowserWrite=await browserWrite;assert(unknownBrowserWrite.isError);assert.match(unknownBrowserWrite.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);
      await shutdownBrowser();
      await writeFile(packetPath,JSON.stringify({format:'axiom-w5-browser-capture-v1',revision:webBuild.sourceRevision,webBuild,wasmSha256,originalResources,oldTarget:target,checkpoint:firstCheckpoint}),{flag:'wx'});
      console.log(JSON.stringify({stage:'capture',sdk:webBuild.sdkVersion,webRevision:webBuild.sourceRevision,wasmSha256,resource:originalResources[0].sha256}));
      return;
    }
    let webBuild,originalResources,oldTarget,firstCheckpoint,inputSha256;
    const config={origin:'http://127.0.0.1:43083',board,browserToken,peerId:'device-a',documentId,directory,library:path.join(native,'lib/axiom.framework/axiom'),autoAuthorize:true,clients:[{token:clientToken,targets:[board]},{token:peerToken,targets:[board]},{token:readToken,targets:[{...board,permissions:['read']}]}]};
    if(stage==='native'){
      const rawInput=await readFile(inPath);inputSha256=sha256(rawInput);
      const captured=JSON.parse(rawInput.toString('utf8'));
      assert.equal(captured.format,'axiom-w5-browser-capture-v1');
      assert.equal(captured.wasmSha256,wasmSha256);
      assert.equal(captured.originalResources.length,1);
      webBuild=captured.webBuild;originalResources=captured.originalResources;oldTarget=captured.oldTarget;firstCheckpoint=captured.checkpoint;
      daemon=service();gateway=await daemon.send('start',{config});
      const browserGrant=await daemon.send('beginBrowser');
      assert.equal(firstCheckpoint?.restore?.documentRevision,browserGrant.nextRevision);
      client=await connect(clientToken);
    }else{
      await new Promise(resolve=>http.listen(0,'127.0.0.1',resolve));server=http;origin=`http://127.0.0.1:${http.address().port}`;
      config.origin=origin;
      daemon=service();gateway=await daemon.send('start',{config});const browserGrant=await daemon.send('beginBrowser');
      await launch();webBuild=await evaluate('window.w5.open()');assert.equal(webBuild.sdkVersion,'2.12.1.0');assert.equal(webBuild.sdkVersion,expectedSdkVersion);
      await evaluate('window.w5.importFont()');
      await evaluate(`window.w5.start(${JSON.stringify(`ws://127.0.0.1:${gateway.port}/agent`)},${JSON.stringify(browserToken)})`);
      for(let n=0;n<200&&await evaluate('window.w5.state()')!=='connected';n++)await delay(25);
      assert.equal(await evaluate('window.w5.state()'),'connected');client=await connect(clientToken);
      let target=result(await call(client,'live_targets'))[0],read=result(await call(client,'live_read',{target}));
      assert.equal(result(await call(client,'live_import',{target,basis:read.basis,scene:{version:1,objects:[shape]}})).status,'applied');
      originalResources=await evaluate('window.w5.resources()');assert.equal(originalResources.length,1);
      read=result(await call(client,'live_read',{target}));const original=read.scene.objects[0],preHandoff={...original,transform:[1,0,0,1,40,30]};
      await evaluate('window.w5.holdNext()');const browserWrite=call(client,'live_patch',{target,basis:read.basis,changes:[{action:'update',before:original,after:preHandoff}]});
      for(let n=0;n<200&&!await evaluate('window.w5.committed()');n++)await delay(25);assert(await evaluate('window.w5.committed()'));
      assert.equal(await evaluate('window.w5.writes()'),1);oldTarget=target;
      firstCheckpoint=await evaluate(`window.w5.closeAndCapture(${JSON.stringify(browserGrant.nextRevision)})`);assert(await evaluate('window.w5.oldRejected()'));
      const unknownBrowserWrite=await browserWrite;assert(unknownBrowserWrite.isError);assert.match(unknownBrowserWrite.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);
      await shutdownBrowser();
    }
    await daemon.send('takeFromBrowser',{checkpoint:firstCheckpoint,authorize:true});await waitAgent();
    peer=await connect(peerToken);readonly=await connect(readToken);
    let target=result(await call(client,'live_targets'))[0];assert.notEqual(target.connectionId,oldTarget.connectionId);
    assert((await call(client,'live_read',{target:oldTarget})).isError);
    let read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects.length,1);assert.equal(read.scene.objects[0].transform[4],40);
    assert((await call(peer,'live_patch',{target,basis:read.basis,changes:[]})).isError);
    const ro=result(await call(readonly,'live_read',{target}));assert((await call(readonly,'live_patch',{target,basis:ro.basis,changes:[]})).isError);
    read=result(await call(client,'live_read',{target}));const before=read.scene.objects[0],after={...before,transform:[1,0,0,1,70,30]};
    assert.equal(result(await call(client,'live_patch',{target,basis:read.basis,changes:[{action:'update',before,after}]})).status,'applied');
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects[0].transform[4],70);
    assert.equal((await call(client,'live_screenshot',{target})).content[0].mimeType,'image/png');
    const oldHeadless=target, oldBasis=read.basis;
    const firstPid=daemon.child.pid;await stopGateway();
    daemon=service();assert.notEqual(daemon.child.pid,firstPid);gateway=await daemon.send('start',{config});await waitAgent();client=await connect(clientToken);target=result(await call(client,'live_targets'))[0];
    assert.notEqual(target.connectionId,oldHeadless.connectionId);assert((await call(client,'live_read',{target:oldHeadless})).isError);
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects[0].transform[4],70);
    const {checkpoint}=await daemon.send('giveToBrowser');assert((await call(client,'live_read',{target})).isError);
    // A PR framework has no publishable native-manifest. Its caller validates
    // the signed copy and both installs before handing us the native revision.
    const nativeRevision=process.env.AXIOM_W5_PR_NATIVE_REVISION ??
      JSON.parse(await readFile(path.join(native,'native-manifest.json'),'utf8')).source_revision;
    if(stage==='native'){
      const bundle=verifyReviewedEnv(nativeRevision);
      assert.match(nativeRevision,/^[0-9a-f]{40}$/);
      assert.equal(nativeRevision,process.env.GITHUB_SHA);
      const {createHeadlessController}=await import('../../../sdk/native/node/controller.mjs');
      const probe=await createHeadlessController({library:config.library,options:{documentId,permission:'localSingleUser'}});
      let installed;
      try {
        installed=await probe.readBuildInfo();
        assert.equal(installed.sourceRevision,nativeRevision);
        assert.equal(installed.dirty,false);
        for(const key of ['sourceRevision','sdkVersion','apiVersion','dirty'])assert.equal(installed[key],webBuild[key]);
      } finally {await probe.close();}
      await writeFile(outPath,JSON.stringify({format:'axiom-w5-browser-native-v1',parent:bundle.parent,child:bundle.child,merge:bundle.merge,tree:bundle.tree,webReceipt:process.env.WEB_RECEIPT,inputSha256,wasmSha256,webBuild,nativeBuild:installed,originalResources,scene:read.scene,oldBasis,checkpoint}),{flag:'wx'});
      console.log(JSON.stringify({stage:'native',sdk:installed.sdkVersion,native:nativeRevision,wasmSha256,inputSha256,resource:originalResources[0].sha256}));
      return;
    }
    await launch();const reopenedBuild=await evaluate(`window.w5.open(${JSON.stringify(checkpoint)})`);assert.equal(reopenedBuild.sdkVersion,'2.12.1.0');assert.equal(reopenedBuild.sdkVersion,expectedSdkVersion);
    assert.deepEqual((await evaluate('window.w5.read()')).scene,read.scene);
    assert.deepEqual(await evaluate('window.w5.resources()'),originalResources);
    assert(await evaluate(`window.w5.staleRejected(${JSON.stringify(oldBasis)})`));
    if(process.env.AXIOM_W5_PR_NATIVE_REVISION!==undefined){
      if(process.env.GITHUB_EVENT_NAME==='workflow_dispatch')verifyReviewedEnv(nativeRevision);
      else assert.equal(process.env.GITHUB_EVENT_NAME,'pull_request');
      assert.match(nativeRevision,/^[0-9a-f]{40}$/);
      assert.equal(nativeRevision,process.env.GITHUB_SHA);
      const {createHeadlessController}=await import('../../../sdk/native/node/controller.mjs');
      const probe=await createHeadlessController({library:config.library,options:{documentId,permission:'localSingleUser'}});
      try {
        const installed=await probe.readBuildInfo();
        assert.equal(installed.sourceRevision,nativeRevision);
        assert.equal(installed.dirty,false);
        for(const key of ['sourceRevision','sdkVersion','apiVersion','dirty']){
          assert.equal(installed[key],webBuild[key]);
          assert.equal(installed[key],reopenedBuild[key]);
        }
      } finally {await probe.close();}
    }
    console.log(JSON.stringify({sdk:webBuild.sdkVersion,webRevision:webBuild.sourceRevision,webDirty:webBuild.dirty,wasmSha256,native:nativeRevision,resource:originalResources[0].sha256}));
  } finally {
    await stopGateway();if(browser)await shutdownBrowser();
    if(server)await new Promise(resolve=>http.close(resolve));await rm(root,{recursive:true,force:true,maxRetries:30,retryDelay:250});
  }
});
