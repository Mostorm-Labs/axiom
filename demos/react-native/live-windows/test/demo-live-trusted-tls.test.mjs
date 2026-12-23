// The registration host below is a test fixture for 49's proposed wire format.
// Identity is authenticated by real TLS; Controller and grant store are mocks.
import test from 'node:test';
import assert from 'node:assert/strict';
import {createRequire} from 'node:module';
import {pathToFileURL} from 'node:url';
import {randomUUID} from 'node:crypto';
import {createTrustedDemoAgent} from '../../src/demo-live-trusted.mjs';
import {createLoopbackTlsHost} from '../tls-host.mjs';
import {createTestCertificates} from './test-certificates.mjs';

const root = (process.env.AXIOM_P1_TRUSTED_49_DIR || process.cwd() + '/packages/axiom-mcp/src');
test('trusted Agent and 49 route use real mTLS with a simulated registration host', {skip:!root}, async () => {
  const {LiveRpcServer} = await import(pathToFileURL(`${root}/live-rpc.ts`).href);
  const {WebSocket,WebSocketServer} = createRequire(`${root}/package.json`)('ws');
  const {load,cleanup} = createTestCertificates();
  const credentials = {key:load('server.key'),cert:load('server.crt'),ca:load('ca.crt')};
  let saved = {version:1,devices:[]}, policy, host, latestSocket, targetResolve, writes = 0, scene = {version:1,objects:[]};
  const store = {load:async()=>structuredClone(saved),save:async value=>{saved=structuredClone(value);}};
  const rpc = new LiveRpcServer('test-only-local-token-at-least-32-bytes',new Set(['http://localhost']));
  const proxy = {enableTrustedTransport(value) {policy=value;return rpc.enableTrustedTransport(value);}};
  const basis = {owner:'sdk',generation:'1',target:{viewEpoch:'2'}};
  const controller = {readBuildInfo:async()=>({features:{imageExport:1}}),
    exportSceneJson:async()=>({basis,scene}),importSceneJson:async input=>{writes++;scene=input;return {status:'applied'};},
    applyScenePatch:async changes=>{writes++;scene={version:1,objects:changes};return {status:'applied'};},
    exportImage:async()=>({mimeType:'image/png',bytes:new Uint8Array([1,2,3]),width:1,height:1,generation:'1'})};
  let paired = false;
  try {
    host = await createLoopbackTlsHost({credentials,store,WebSocketServer,rpc:proxy,onPeer:({handle}) => {
      const socket = policy.resolve(handle).socket;
      socket.once('message',async raw => {
        try {
          const message = JSON.parse(raw.toString());
          assert.equal(message.method,'session.register');assert.equal(message.params.protocol,'axiom-live-trusted/1');
          if (!paired) {await host.pair(handle);await host.grantBoard(handle,message.params);paired=true;}
          const {protocol,...registration} = message.params;
          const target = host.register(handle,registration);
          socket.send(JSON.stringify({jsonrpc:'2.0',id:message.id,result:{protocol,connectionId:target.connectionId}}));
          targetResolve(target);
        } catch {socket.terminate();}
      });
    }});
    const port = await host.listen(0);
    const agent = createTrustedDemoAgent({controller,sessionId:'s',canvasId:'c',newId:randomUUID,
      openVerifiedSocket:async()=>{latestSocket=new WebSocket(`wss://127.0.0.1:${port}/axiom`,{
        ca:load('ca.crt'),key:load('a.key'),cert:load('a.crt')});return latestSocket;}});
    let targetPromise = new Promise(resolve=>{targetResolve=resolve;});
    await agent.start(); let target = await targetPromise;
    await new Promise(resolve=>setTimeout(resolve,0)); assert.deepEqual(agent.target,target);
    const first = await rpc.call(target,'scene.read');
    await rpc.call(target,'scene.patch',{basis:first.basis,changes:[{id:'one'}]});
    const after = await rpc.call(target,'scene.read');assert.deepEqual(after.scene.objects,[{id:'one'}]);
    const image = await rpc.call(target,'scene.screenshot');assert.equal(image.data,'AQID');
    latestSocket.terminate();
    await new Promise(resolve=>setTimeout(resolve,10));
    assert.equal(agent.state,'disconnected');
    targetPromise = new Promise(resolve=>{targetResolve=resolve;});
    await agent.start();const fresh = await targetPromise;
    await new Promise(resolve=>setTimeout(resolve,0));
    assert.notEqual(fresh.connectionId,target.connectionId);
    assert.throws(()=>rpc.select(target),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>rpc.call(fresh,'scene.patch',{basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    await rpc.call(fresh,'scene.read');assert.equal(writes,1);agent.stop();target=fresh;
  } finally {if (host) await host.close();await rpc.close();cleanup();}
});
