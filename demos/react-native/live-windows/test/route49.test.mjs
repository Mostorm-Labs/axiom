// Opt-in: AXIOM_P1_49_DIR contains the committed 49 live-rpc.ts and its ws
// dependency in an isolated directory. Authentication in this test is simulated.
import test from 'node:test';
import assert from 'node:assert/strict';
import {createRequire} from 'node:module';
import {pathToFileURL} from 'node:url';
import {createLiveAgent} from '../../../../packages/axiom-live/index.mjs';
import {createWindowsLiveHost} from '../host.mjs';
import {createPairingPolicy} from '../pairing.mjs';

const root = (process.env.AXIOM_P1_49_DIR || process.cwd() + '/packages/axiom-mcp/src');
test('49 loopback routing with simulated authenticated board grants', {skip:!root}, async () => {
  const {LiveRpcServer} = await import(pathToFileURL(`${root}/live-rpc.ts`).href);
  const require = createRequire(`${root}/package.json`), WS = require('ws');
  const origin = 'http://localhost:5173', token = 'local-simulation-only-token-32-bytes';
  const rpc = new LiveRpcServer(token,new Set([origin]));
  const port = await rpc.listen(0), sockets = [];
  class Socket extends WS { constructor(url) { super(url,{origin}); sockets.push(this); } }
  const policy = createPairingPolicy({authenticate:async proof => {
    if (!proof.verified) throw new Error('SIMULATED_AUTH_FAILURE');
    return {identity:proof.identity,active:() => proof.open};
  }});
  const proof = identity => ({identity,verified:true,open:true});
  const connection = proof('simulated-device-a');
  const {device,connection:lease} = policy.pair(await policy.observe(connection));
  let next = 0, writes = 0, finishWrite, settleWrite, scene = {version:1,objects:[]};
  const writeStarted = new Promise(resolve => {settleWrite=resolve;});
  const basis = {owner:'a',documentId:'board-a',generation:'1',target:{viewEpoch:'42'}};
  const controller = {
    readBuildInfo:async () => ({features:{imageExport:1}}),
    exportSceneJson:async () => ({basis,scene}),
    importSceneJson:async () => {writes++; settleWrite(); return new Promise(resolve => {finishWrite=resolve;});},
    applyScenePatch:async changes => {scene = {version:1,objects:changes}; return {status:'applied'};},
    exportImage:async () => ({mimeType:'image/png',bytes:new Uint8Array([1,2,3]),width:1,height:1,generation:'1'}),
  };
  let resolveConnected, connected = new Promise(resolve => {resolveConnected=resolve;});
  const host = createWindowsLiveHost({createAgent:options => createLiveAgent({...options,reconnectDelay:1}),
    newId:() => `mock-${++next}`, WebSocket:Socket,
    onState:state => {if (state === 'connected') resolveConnected();}});
  const boardKey = target => JSON.stringify([target.sessionId,target.canvasId]);
  const select = (connectionLease,target) => {policy.authorize(connectionLease,boardKey(target)); return rpc.select(target);};
  try {
    await host.grantLoopback({controller,url:`ws://127.0.0.1:${port}`,token}); await connected;
    const target = host.target;
    assert.equal(rpc.sessions()[0].canvases.length,1);
    assert.throws(() => select(lease,target),/PEER_UNAVAILABLE/);
    policy.grantBoard(device,boardKey(target)); assert.deepEqual(select(lease,target),target);
    assert.throws(() => select(lease,{...target,canvasId:'foreign'}),/PEER_UNAVAILABLE/);
    assert.throws(() => select(lease,{...target,connectionId:'foreign'}),/LIVE_TARGET_UNAVAILABLE/);
    const wrong = await policy.observe(proof('simulated-device-b'));
    assert.throws(() => policy.reconnect(wrong),/PEER_UNAVAILABLE/);
    const read = await rpc.call(select(lease,target),'scene.read'); assert.deepEqual(read.basis,basis);
    const image = await rpc.call(select(lease,target),'scene.screenshot'); assert.equal(image.data,'AQID');
    const patch = await rpc.call(select(lease,target),'scene.patch',{basis,changes:[{id:'item'}]});
    assert.equal(patch.status,'applied');
    const afterPatch = await rpc.call(select(lease,target),'scene.read');
    assert.deepEqual(afterPatch.scene.objects,[{id:'item'}]);
    const result = rpc.call(select(lease,target),'scene.import',{basis,scene:{version:1,objects:[]}});
    const unknown = assert.rejects(result,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await writeStarted;
    connected = new Promise(resolve => {resolveConnected=resolve;});
    sockets.at(-1).terminate(); await unknown; await connected;
    connection.open = false;
    assert.throws(() => select(lease,target),/PEER_UNAVAILABLE/);
    const newProof = proof('simulated-device-a'), resumed = policy.reconnect(await policy.observe(newProof));
    const fresh = host.target; assert.notEqual(fresh.connectionId,target.connectionId);
    assert.throws(() => select(resumed,target),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(() => rpc.call(select(resumed,fresh),'scene.import',{basis,scene:{version:1,objects:[]}}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    finishWrite({status:'applied'});
    const reread = await rpc.call(select(resumed,fresh),'scene.read');
    assert.deepEqual(reread.basis,basis); assert.equal(writes,1);
    policy.revokeBoard(device,boardKey(fresh));
    assert.throws(() => select(resumed,fresh),/PEER_UNAVAILABLE/);
    rpc.revoke(fresh); host.revoke();
    assert.throws(() => rpc.select(fresh),/LIVE_TARGET_UNAVAILABLE/);
  } finally {host.close(); policy.close(); await rpc.close();}
});
