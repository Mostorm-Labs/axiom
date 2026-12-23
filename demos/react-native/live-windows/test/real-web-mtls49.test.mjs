// Real Web SDK Controllers in isolated Chrome, 51's trusted Agent and loopback
// mTLS host, and 49's committed wire route. Node replaces only the Windows
// native socket/credentials and the consent stores; no Windows claim is made.
import test from 'node:test';
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {readFile} from 'node:fs/promises';
import {createHash,randomBytes,X509Certificate} from 'node:crypto';
import {createRequire} from 'node:module';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
import {once} from 'node:events';
import {createTestCertificates} from './test-certificates.mjs';
import {createLoopbackTlsHost} from '../tls-host.mjs';
import {createMountedLiveAdapter} from '../../src/demo-live-native-adapter.mjs';
import {createDemoLiveControl} from '../../src/demo-live-control.mjs';

const sdk=process.env.AXIOM_P1_WEB_SDK, root=(process.env.AXIOM_P1_WIRE49_DIR || process.cwd() + '/packages/axiom-mcp/src'), modules=process.env.AXIOM_P1_BROWSER_MODULES;
const chrome=process.env.AXIOM_P1_CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const shape=(id,x)=>({id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,x,30],width:50,height:50,
  style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}});
const deferred=()=>{let resolve;const promise=new Promise(r=>{resolve=r;});return {promise,resolve};};

test('real Web Controllers through 51 mTLS and 49 wire: grants, PNG, revocation and unknown write',
  {skip:!(sdk&&root&&modules)&&'set AXIOM_P1_WEB_SDK, AXIOM_P1_WIRE49_DIR and AXIOM_P1_BROWSER_MODULES',timeout:90000},async()=>{
  for(const entry of [sdk,root,modules,chrome]) assert.ok(path.isAbsolute(entry));
  const {chromium}=await import(pathToFileURL(path.join(modules,'playwright-core/index.mjs')).href);
  const {LiveRpcServer}=await import(pathToFileURL(path.join(root,'live-rpc.ts')).href);
  const {WebSocket,WebSocketServer}=createRequire(path.join(root,'package.json'))('ws');
  const {load,cleanup}=createTestCertificates();
  const hash=cert=>createHash('sha256').update(new X509Certificate(cert).raw).digest('hex');
  const client=hash(load('a.crt')), server=hash(load('server.crt'));
  const boardIds=['19700000000000000000000000000001','19700000000000000000000000000002'];
  const http=createServer(async(req,res)=>{
    try {
      const pathname=new URL(req.url,'http://127.0.0.1').pathname;
      if(pathname==='/') {res.writeHead(200,{'content-type':'text/html'});res.end('<!doctype html><div id="a" style="width:300px;height:300px"></div><div id="b" style="width:300px;height:300px"></div>');return;}
      if(!pathname.startsWith('/sdk/'))throw Error('path');
      const file=path.resolve(sdk,'.'+pathname.slice(4));if(!file.startsWith(path.resolve(sdk)+path.sep))throw Error('path');
      res.writeHead(200,{'content-type':file.endsWith('.wasm')?'application/wasm':file.endsWith('.mjs')?'text/javascript':'application/octet-stream'});res.end(await readFile(file));
    } catch {res.writeHead(404);res.end();}
  });
  const rpc=new LiveRpcServer('test-only-local-token-at-least-32-bytes',new Set(['http://localhost']));
  let saved={version:1,devices:[{peerId:client,boards:boardIds.map(canvasId=>({sessionId:client,canvasId}))}]};
  const hostStore={load:async()=>structuredClone(saved),save:async value=>{saved=structuredClone(value);}};
  const registrations=new Map(), peers=[];
  let host,browser,context,page;const controls=[];let releaseWrite=()=>{};
  try {
    await new Promise(resolve=>http.listen(0,'127.0.0.1',resolve));
    browser=await chromium.launch({executablePath:chrome,headless:true,args:process.platform==='darwin'?['--use-mock-keychain']:[]});
    context=await browser.newContext({viewport:{width:800,height:800}});page=await context.newPage();
    await page.goto(`http://127.0.0.1:${http.address().port}/`);
    await page.evaluate(async ids=>{const {createController}=await import('/sdk/axiom.mjs');
      window.controllers=await Promise.all(ids.map((documentId,i)=>createController({mount:document.getElementById(i?'b':'a'),documentId,permission:'localSingleUser'})));
    },boardIds);
    const build=await page.evaluate(()=>window.controllers[0].readBuildInfo());
    console.log('WEB_EVIDENCE',JSON.stringify({browser:browser.version(),build:{sdkVersion:build.sdkVersion,sourceRevision:build.sourceRevision,dirty:build.dirty},wasmSha256:createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex')}));
    const sockets=new Map();
    const push=(s,value)=>{if(s.wait){const resolve=s.wait;s.wait=undefined;resolve(value);}else s.queue.push(value);};
    const native={capabilities:async()=>JSON.stringify({verifiedTls:true,protectedPrivateKey:true,loopbackOnly:true}),newId:async()=>randomBytes(16).toString('hex'),
      open:async(token,clientId,serverId,port)=>{assert.equal(clientId,client);assert.equal(serverId,server);const state={queue:[]};sockets.set(token,state);
        const socket=new WebSocket(`wss://127.0.0.1:${port}/axiom`,{ca:load('ca.crt'),key:load('a.key'),cert:load('a.crt')});state.socket=socket;
        socket.on('message',data=>push(state,'m'+data.toString()));socket.on('close',()=>push(state,'c'));socket.on('error',()=>{});
        await once(socket,'open');assert.equal(createHash('sha256').update(socket._socket.getPeerCertificate().raw).digest('hex'),server);return token;},
      receive:token=>{const state=sockets.get(token);return state.queue.length?Promise.resolve(state.queue.shift()):new Promise(resolve=>{state.wait=resolve;});},
      send:async(token,value)=>new Promise((resolve,reject)=>sockets.get(token).socket.send(value,error=>error?reject(error):resolve())),
      close:async token=>{const state=sockets.get(token);if(state){state.socket.terminate();push(state,'c');}}};
    host=await createLoopbackTlsHost({credentials:{key:load('server.key'),cert:load('server.crt'),ca:load('ca.crt')},store:hostStore,WebSocketServer,rpc,wireRegistration:true,
      onPeer:peer=>peers.push(peer),onRegistered:target=>registrations.get(target.canvasId)?.resolve(target)});
    const port=await host.listen(0);
    let hold=false,writes=0,admitted=deferred(),release=deferred();releaseWrite=()=>release.resolve();
    const method=(i,name,args=[])=>page.evaluate(async ({i,name,args})=>{
      const value=await window.controllers[i][name](...args);
      if(name==='exportImage')return {...value,bytes:Array.from(value.bytes)};
      return value;
    },{i,name,args});
    for(let i=0;i<2;i++) {
      let local=JSON.stringify({version:1,devices:[]}),held=false;
      const store={acquire:async()=>{if(held)throw Error('busy');held=true;},release:async()=>{held=false;},load:async()=>local,save:async value=>{if(!held)throw Error('lock');local=value;}};
      const controller={readState:()=>method(i,'readState'),readBuildInfo:()=>method(i,'readBuildInfo'),exportSceneJson:()=>method(i,'exportSceneJson'),
        importSceneJson:async(...args)=>{writes++;return method(i,'importSceneJson',args);},
        applyScenePatch:async(...args)=>{writes++;const result=await method(i,'applyScenePatch',args);if(hold&&i===0){admitted.resolve();await release.promise;}return result;},exportImage:async(...args)=>{const image=await method(i,'exportImage',args);return {...image,bytes:Uint8Array.from(image.bytes)};}};
      const adapter=createMountedLiveAdapter({native,security:{inspectClientCertificate:async()=>true},store,controller,clientFingerprint:client,serverFingerprint:server,port});
      const control=createDemoLiveControl(adapter,controller);controls.push(control);
      assert.equal(control.state.phase,'off');assert.equal(rpc.targets().length,i);
      await control.begin();await control.confirm();const wait=deferred();registrations.set(boardIds[i],wait);await control.grant();await wait.promise;
    }
    const targetA=rpc.targets().find(t=>t.canvasId===boardIds[0]),targetB=rpc.targets().find(t=>t.canvasId===boardIds[1]);
    assert.ok(targetA&&targetB);assert.throws(()=>rpc.select({...targetA,canvasId:targetB.canvasId}),/LIVE_TARGET_UNAVAILABLE/);
    const a0=await rpc.call(targetA,'scene.read'),b0=await rpc.call(targetB,'scene.read');
    const aShape=shape('10000000000000000000000000000001',10),bShape=shape('10000000000000000000000000000002',100);
    assert.equal((await rpc.call(targetA,'scene.import',{basis:a0.basis,scene:{version:1,objects:[aShape]}})).status,'applied');
    assert.equal((await rpc.call(targetB,'scene.import',{basis:b0.basis,scene:{version:1,objects:[bShape]}})).status,'applied');
    const ar=await rpc.call(targetA,'scene.read'),br=await rpc.call(targetB,'scene.read');
    assert.equal(ar.scene.objects[0].id,aShape.id);assert.equal(br.scene.objects[0].id,bShape.id);
    assert.throws(()=>rpc.call(targetA,'scene.patch',{basis:br.basis,changes:[]}),/LIVE_BASIS_MISMATCH_NOT_DISPATCHED/);
    const png=await rpc.call(targetA,'scene.screenshot');assert.equal(png.mimeType,'image/png');
    const dimensions=await page.evaluate(async data=>{const blob=await (await fetch(`data:image/png;base64,${data}`)).blob();const bitmap=await createImageBitmap(blob);return {width:bitmap.width,height:bitmap.height};},png.data);
    assert.deepEqual(dimensions,{width:png.width,height:png.height});assert.ok(png.width>0&&png.height>0);
    hold=true;const before=ar.scene.objects[0],changed={...before,transform:[1,0,0,1,70,30]};
    const pending=rpc.call(targetA,'scene.patch',{basis:ar.basis,changes:[{action:'update',before,after:changed}]});
    await Promise.race([admitted.promise,pending.then(()=>{throw Error('write returned before hold');},e=>{throw Error('write failed before hold: '+e.message);})]);const unknown=assert.rejects(pending,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await host.revokeBoardForDevice(client,{sessionId:client,canvasId:boardIds[0]});await unknown;
    assert.throws(()=>rpc.select(targetA),/LIVE_TARGET_UNAVAILABLE/);
    assert.equal((await rpc.call(targetB,'scene.read')).scene.objects[0].id,bShape.id);
    release.resolve();await new Promise(resolve=>setImmediate(resolve));assert.equal(writes,3);
    // Board B remains live and may explicitly authorize A again on the host.
    let granted=false;for(const peer of peers) {try {await host.grantBoard(peer.handle,{sessionId:client,canvasId:boardIds[0]});granted=true;break;}catch {}}
    assert.ok(granted);await controls[0].stop();
    await controls[0].begin();await controls[0].confirm();const next=deferred();registrations.set(boardIds[0],next);await controls[0].grant();const fresh=await next.promise;
    assert.notEqual(fresh.connectionId,targetA.connectionId);assert.throws(()=>rpc.select(targetA),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>rpc.call(fresh,'scene.patch',{basis:ar.basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    const reread=await rpc.call(fresh,'scene.read');assert.equal(reread.scene.objects[0].transform[4],70);assert.equal(writes,3);
    assert.equal((await rpc.call(targetB,'scene.read')).scene.objects[0].id,bShape.id);
    console.log('REAL_WEB_MTLS_RESULT two boards, PNG decode, revoke isolation, unknown write, reconnect and no replay');
  } finally {releaseWrite();for(const control of controls)await control.stop().catch(()=>{});if(host)await host.close();await rpc.close();
    if(context)await context.close();if(browser)await browser.close();if(http.listening)await new Promise(resolve=>http.close(resolve));cleanup();}
});
