// Real mTLS and 49 wire handler; the Controller and persisted consent are mocks.
import test from 'node:test';
import assert from 'node:assert/strict';
import {createRequire} from 'node:module';
import {pathToFileURL} from 'node:url';
import {createHash,randomUUID,X509Certificate} from 'node:crypto';
import {createTrustedDemoAgent} from '../../src/demo-live-trusted.mjs';
import {createLoopbackTlsHost} from '../tls-host.mjs';
import {createTestCertificates} from './test-certificates.mjs';

const root = (process.env.AXIOM_P1_WIRE49_DIR || process.cwd() + '/packages/axiom-mcp/src');
test('49 wire registration fences a single board without replaying admitted writes', {skip:!root}, async () => {
  const {LiveRpcServer} = await import(pathToFileURL(`${root}/live-rpc.ts`).href);
  const {WebSocket,WebSocketServer} = createRequire(`${root}/package.json`)('ws');
  const {load,cleanup} = createTestCertificates();
  const peerId = createHash('sha256').update(new X509Certificate(load('a.crt')).raw).digest('hex');
  let saved = {version:1,devices:[{peerId,boards:[{sessionId:'s',canvasId:'a'},{sessionId:'s',canvasId:'b'}]}]};
  const store = {load:async()=>structuredClone(saved),save:async value=>{saved=structuredClone(value);}};
  const credentials = {key:load('server.key'),cert:load('server.crt'),ca:load('ca.crt')};
  const rpc = new LiveRpcServer('test-only-local-token-at-least-32-bytes',new Set(['http://localhost']));
  const peers = [], waiting = new Map();
  let host, finishWrite, admittedWrite, writes = 0;
  const registered = board => new Promise(resolve=>waiting.set(board,resolve));
  const makeAgent = (canvas,port,name='a') => {
    let scene = {version:1,objects:[]};
    let disconnectedResolve;
    const disconnected = new Promise(resolve=>{disconnectedResolve=resolve;});
    const basis = {owner:canvas,generation:'1',target:{viewEpoch:'2'}};
    const controller = {readBuildInfo:async()=>({features:{imageExport:1}}),
      exportSceneJson:async()=>({basis,scene}),
      importSceneJson:async()=>{writes++;admittedWrite();return new Promise(resolve=>{finishWrite=resolve;});},
      applyScenePatch:async changes=>{scene={version:1,objects:changes};return {status:'applied'};},
      exportImage:async()=>({mimeType:'image/png',bytes:new Uint8Array([1,2,3]),width:1,height:1,generation:'1'})};
    const agent = createTrustedDemoAgent({controller,sessionId:'s',canvasId:canvas,newId:randomUUID,
      onState:state=>{if (state === 'disconnected') disconnectedResolve();},
      openVerifiedSocket:async()=>new WebSocket(`wss://127.0.0.1:${port}/axiom`,{
        ca:load('ca.crt'),key:load(`${name}.key`),cert:load(`${name}.crt`)})});
    return {agent,basis,disconnected};
  };
  try {
    host = await createLoopbackTlsHost({credentials,store,WebSocketServer,rpc,wireRegistration:true,
      onPeer:peer=>peers.push(peer),onRegistered:target=>waiting.get(target.canvasId)?.(target)});
    const port = await host.listen(0), wrong = makeAgent('a',port,'b');
    await wrong.agent.start();await wrong.disconnected;
    assert.equal(wrong.agent.target,null);assert.deepEqual(rpc.targets(),[]);
    const a = makeAgent('a',port), b = makeAgent('b',port);
    let registeredA = registered('a'); await a.agent.start(); const targetA = await registeredA;
    const registeredB = registered('b'); await b.agent.start(); const targetB = await registeredB;
    const authorizedPeers = peers.filter(peer => peer.peerId === peerId);
    assert.equal(authorizedPeers.length,2);
    const first = await rpc.call(targetA,'scene.read');
    await rpc.call(targetA,'scene.patch',{basis:first.basis,changes:[{id:'one'}]});
    assert.deepEqual((await rpc.call(targetA,'scene.read')).scene.objects,[{id:'one'}]);
    assert.deepEqual((await rpc.call(targetB,'scene.read')).scene.objects,[]);
    assert.equal((await rpc.call(targetA,'scene.screenshot')).data,'AQID');
    const admitted = new Promise(resolve=>{admittedWrite=resolve;});
    const result = rpc.call(targetA,'scene.import',{basis:a.basis,scene:{version:1,objects:[]}});
    const unknown = assert.rejects(result,/LIVE_WRITE_OUTCOME_UNKNOWN/); await admitted;
    await host.revokeBoard(authorizedPeers[0].handle,{sessionId:'s',canvasId:'a'});await unknown;await a.disconnected;
    assert.throws(()=>rpc.select(targetA),/LIVE_TARGET_UNAVAILABLE/);
    assert.deepEqual((await rpc.call(targetB,'scene.read')).scene.objects,[]);
    finishWrite({status:'applied'});await new Promise(resolve=>setTimeout(resolve,0));
    assert.equal(writes,1);
    await host.grantBoard(authorizedPeers[1].handle,{sessionId:'s',canvasId:'a'});
    registeredA = registered('a');await a.agent.start();const fresh = await registeredA;
    assert.notEqual(fresh.connectionId,targetA.connectionId);
    assert.throws(()=>rpc.select(targetA),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>rpc.call(fresh,'scene.patch',{basis:a.basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    await rpc.call(fresh,'scene.read');assert.equal(writes,1);
    a.agent.stop();b.agent.stop();
  } finally {if (host) await host.close();await rpc.close();cleanup();}
});
