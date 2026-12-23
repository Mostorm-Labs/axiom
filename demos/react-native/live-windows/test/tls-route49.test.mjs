// Run against an isolated copy of 49's committed trusted-route implementation.
import test from 'node:test';
import assert from 'node:assert/strict';
import {createRequire} from 'node:module';
import {pathToFileURL} from 'node:url';
import {once} from 'node:events';
import {createLoopbackTlsHost} from '../tls-host.mjs';
import {createTestCertificates} from './test-certificates.mjs';

const root = (process.env.AXIOM_P1_TRUSTED_49_DIR || process.cwd() + '/packages/axiom-mcp/src');
test('49 trusted route uses verified TLS handles and fences revoked boards', {skip:!root}, async () => {
  const {LiveRpcServer} = await import(pathToFileURL(`${root}/live-rpc.ts`).href);
  const {WebSocket,WebSocketServer} = createRequire(`${root}/package.json`)('ws');
  const {load,cleanup} = createTestCertificates();
  const credentials = {key:load('server.key'),cert:load('server.crt'),ca:load('ca.crt')};
  let saved = {version:1,devices:[]}, peerResolve, rpc, host;
  const store = {load:async()=>structuredClone(saved),save:async value=>{saved=structuredClone(value);}};
  const start = async () => {
    rpc = new LiveRpcServer('test-only-local-token-at-least-32-bytes',new Set(['http://localhost']));
    const peer = new Promise(resolve=>{peerResolve=resolve;});
    host = await createLoopbackTlsHost({credentials,store,WebSocketServer,rpc,onPeer:value=>peerResolve(value)});
    return {peer,port:await host.listen(0)};
  };
  const socketFor = async (port,name) => {
    const socket = new WebSocket(`wss://127.0.0.1:${port}/axiom`,{
      ca:load('ca.crt'),key:load(`${name}.key`),cert:load(`${name}.crt`)});
    await once(socket,'open'); return socket;
  };
  const registration = {sessionId:'session',canvasId:'board',generation:'generation',
    capabilities:['scene.read','scene.patch','scene.import','scene.screenshot']};
  const basis = {owner:'sdk',generation:'1',target:{viewEpoch:'2'}};
  let scene = {version:1,objects:[]}, pendingWrite, writes = 0;
  const installAgent = socket => socket.on('message',raw => {
    const message = JSON.parse(raw.toString()); let result;
    if (message.method === 'scene.import') {writes++;pendingWrite?.();return;}
    if (message.method === 'scene.read') result = {basis,scene};
    if (message.method === 'scene.patch') {scene={version:1,objects:message.params.changes};result={status:'applied'};}
    if (message.method === 'scene.screenshot') result = {mimeType:'image/png',data:'AQID',width:1,height:1,generation:'1'};
    socket.send(JSON.stringify({jsonrpc:'2.0',id:message.id,result}));
  });
  try {
    const started = await start(), socket = await socketFor(started.port,'a'), peer = await started.peer;
    installAgent(socket);
    assert.throws(()=>host.register(peer.handle,registration),/PEER_UNAVAILABLE/);
    await host.pair(peer.handle); await host.grantBoard(peer.handle,registration);
    const target = host.register(peer.handle,registration);
    assert.deepEqual(rpc.select(target),target);
    const otherPeer = new Promise(resolve=>{peerResolve=resolve;});
    const otherSocket = await socketFor(started.port,'b'), other = await otherPeer;
    await host.pair(other.handle); await host.grantBoard(other.handle,registration);
    assert.throws(()=>host.register(other.handle,registration),/LIVE_TARGET_UNAVAILABLE/);
    await host.revokeDevice(other.handle); otherSocket.terminate();
    const initial = await rpc.call(target,'scene.read'); assert.deepEqual(initial.basis,basis);
    const patch = await rpc.call(target,'scene.patch',{basis,changes:[{id:'item'}]}); assert.equal(patch.status,'applied');
    const after = await rpc.call(target,'scene.read'); assert.deepEqual(after.scene.objects,[{id:'item'}]);
    const image = await rpc.call(target,'scene.screenshot'); assert.equal(image.data,'AQID');
    const admitted = new Promise(resolve=>{pendingWrite=resolve;});
    const result = rpc.call(target,'scene.import',{basis,scene:{version:1,objects:[]}});
    const unknown = assert.rejects(result,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await admitted; socket.terminate(); await unknown;
    const nextPeer = new Promise(resolve=>{peerResolve=resolve;});
    const next = await socketFor(started.port,'a'), reconnected = await nextPeer; installAgent(next);
    const fresh = host.register(reconnected.handle,registration);
    assert.notEqual(fresh.connectionId,target.connectionId);
    assert.throws(()=>rpc.select(target),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>rpc.call(fresh,'scene.patch',{basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    await rpc.call(fresh,'scene.read');
    const revocation = host.revokeBoard(reconnected.handle,registration);
    assert.throws(()=>rpc.call(fresh,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
    await revocation; next.terminate();
    const thirdPeer = new Promise(resolve=>{peerResolve=resolve;});
    const third = await socketFor(started.port,'a'), current = await thirdPeer; installAgent(third);
    assert.throws(()=>host.register(current.handle,registration),/PEER_UNAVAILABLE/);
    await host.grantBoard(current.handle,registration);
    const thirdTarget = host.register(current.handle,registration);
    await rpc.call(thirdTarget,'scene.read');
    const admittedAgain = new Promise(resolve=>{pendingWrite=resolve;});
    const secondWrite = rpc.call(thirdTarget,'scene.import',{basis,scene:{version:1,objects:[]}});
    const secondUnknown = assert.rejects(secondWrite,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await admittedAgain;
    const deviceRevocation = host.revokeDevice(current.handle);
    assert.throws(()=>rpc.select(thirdTarget),/LIVE_TARGET_UNAVAILABLE/);
    await deviceRevocation; await secondUnknown;
    assert.equal(writes,2); third.terminate();
  } finally {if (host) await host.close();if (rpc) await rpc.close();cleanup();}
});
