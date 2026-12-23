// Node impersonates the native API for this real loopback mTLS integration test.
// It does not test Windows, CNG, Credential Manager or a native Controller.
import test from 'node:test';
import assert from 'node:assert/strict';
import {createHash,randomBytes,X509Certificate} from 'node:crypto';
import {createRequire} from 'node:module';
import {pathToFileURL} from 'node:url';
import {once} from 'node:events';
import {createTestCertificates} from './test-certificates.mjs';
import {createLoopbackTlsHost} from '../tls-host.mjs';
import {createMountedLiveAdapter} from '../../src/demo-live-native-adapter.mjs';
import {createDemoLiveControl} from '../../src/demo-live-control.mjs';

const root=(process.env.AXIOM_P1_WIRE49_DIR || process.cwd() + '/packages/axiom-mcp/src');
test('mounted adapter with real mTLS and 49 wire fences switch, revoke and reconnect', {skip:!root}, async () => {
  const {LiveRpcServer}=await import(pathToFileURL(`${root}/live-rpc.ts`).href);
  const {WebSocket,WebSocketServer}=createRequire(`${root}/package.json`)('ws');
  const {load,cleanup}=createTestCertificates();
  const hash=cert=>createHash('sha256').update(new X509Certificate(cert).raw).digest('hex');
  const client=hash(load('a.crt')), server=hash(load('server.crt')), a='1'.repeat(32), b='2'.repeat(32);
  let saved={version:1,devices:[{peerId:client,boards:[{sessionId:client,canvasId:a}]}]};
  const serverStore={load:async()=>structuredClone(saved),save:async value=>{saved=structuredClone(value);}};
  let local=JSON.stringify({version:1,devices:[]}),held=false,documentId=a,writes=0,finishWrite,writeStarted;
  const store={acquire:async()=>{if(held)throw Error('busy');held=true;},release:async()=>{held=false;},
    load:async()=>local,save:async value=>{if(!held)throw Error('lock');local=value;}};
  const sessions=new Map(), opens=[];
  const push=(s,value)=>{if(s.wait){const resolve=s.wait;s.wait=undefined;resolve(value);}else s.queue.push(value);};
  const native={capabilities:async()=>JSON.stringify({verifiedTls:true,protectedPrivateKey:true,loopbackOnly:true}),
    newId:async()=>randomBytes(16).toString('hex'),
    open:async(token,clientId,serverId,port)=>{
      assert.equal(clientId,client);assert.equal(serverId,server);
      const s={queue:[]};sessions.set(token,s);opens.push(token);
      const socket=new WebSocket(`wss://127.0.0.1:${port}/axiom`,{ca:load('ca.crt'),key:load('a.key'),cert:load('a.crt')});s.socket=socket;
      socket.on('message',data=>push(s,'m'+data.toString()));socket.on('close',()=>push(s,'c'));socket.on('error',()=>{});
      await once(socket,'open');assert.equal(createHash('sha256').update(socket._socket.getPeerCertificate().raw).digest('hex'),server);return token;
    },
    receive:token=>{const s=sessions.get(token);return s.queue.length?Promise.resolve(s.queue.shift()):new Promise(resolve=>{s.wait=resolve;});},
    send:async(token,value)=>{const socket=sessions.get(token).socket;await new Promise((resolve,reject)=>socket.send(value,error=>error?reject(error):resolve()));},
    close:async token=>{const s=sessions.get(token);if(s){s.socket.terminate();push(s,'c');}}};
  const controller={readState:async()=>({documentId,surface:{available:true}}),readBuildInfo:async()=>({features:{imageExport:1}}),
    exportSceneJson:async()=>({basis:{generation:'1'},scene:{version:1,objects:[]}}),
    importSceneJson:async()=>{writes++;writeStarted();return new Promise(resolve=>{finishWrite=resolve;});},
    applyScenePatch:async()=>({status:'applied'}),
    exportImage:async()=>({mimeType:'image/png',bytes:new Uint8Array([1,2,3]),width:1,height:1,generation:'1'})};
  const rpc=new LiveRpcServer('test-only-local-token-at-least-32-bytes',new Set(['http://localhost']));
  let host, registeredResolve, disconnectedResolve, transportPolicy;
  const accepted=[];
  const proxy={enableTrustedTransport(policy){transportPolicy=policy;return rpc.enableTrustedTransport(policy);}};
  const registered=()=>new Promise(resolve=>{registeredResolve=resolve;});
  try {
    host=await createLoopbackTlsHost({credentials:{key:load('server.key'),cert:load('server.crt'),ca:load('ca.crt')},
      store:serverStore,WebSocketServer,rpc:proxy,wireRegistration:true,
      onPeer:peer=>accepted.push(transportPolicy.resolve(peer.handle).socket),onRegistered:target=>registeredResolve?.(target)});
    const port=await host.listen(0);
    const make=()=>createMountedLiveAdapter({native,security:{inspectClientCertificate:async()=>true},store,controller,
      clientFingerprint:client,serverFingerprint:server,port});
    const control=createDemoLiveControl(make(),controller,state=>{if(state.phase==='disconnected')disconnectedResolve?.();});
    await control.begin();await control.confirm();let targetReady=registered();await control.grant();let target=await targetReady;
    const read=await rpc.call(target,'scene.read');await rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    assert.equal((await rpc.call(target,'scene.screenshot')).data,'AQID');
    documentId=b;await assert.rejects(rpc.call(target,'scene.read'),/LIVE_AGENT_ERROR/);documentId=a;
    await rpc.call(target,'scene.read');
    const admitted=new Promise(resolve=>{writeStarted=resolve;});
    const result=rpc.call(target,'scene.import',{basis:{generation:'1'},scene:{version:1,objects:[]}});
    const unknown=assert.rejects(result,/LIVE_WRITE_OUTCOME_UNKNOWN/);await admitted;
    await control.revokeBoard();await unknown;finishWrite({status:'applied'});
    assert.deepEqual(JSON.parse(local).devices[0].boards,[]);assert.equal(writes,1);
    targetReady=registered();await control.grant();target=await targetReady;
    const disconnected=new Promise(resolve=>{disconnectedResolve=resolve;});
    const serverClosed=once(accepted.at(-1),'close');
    sessions.get(opens.at(-1)).socket.terminate();await Promise.all([disconnected,serverClosed]);
    assert.throws(()=>rpc.select(target),/LIVE_TARGET_UNAVAILABLE/);
    targetReady=registered();await control.grant();const fresh=await targetReady;
    assert.notEqual(fresh.connectionId,target.connectionId);
    assert.throws(()=>rpc.call(fresh,'scene.patch',{basis:{generation:'1'},changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    await rpc.call(fresh,'scene.read');assert.equal(writes,1);
    await control.stop();assert.equal(held,false);
    const count=opens.length,restarted=createDemoLiveControl(make(),controller);
    assert.equal(restarted.state.phase,'off');assert.equal(opens.length,count);await restarted.stop();
  } finally {if(host)await host.close();await rpc.close();cleanup();}
});
