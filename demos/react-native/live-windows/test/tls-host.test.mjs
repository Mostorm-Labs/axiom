import test from 'node:test';
import assert from 'node:assert/strict';
import {createRequire} from 'node:module';
import {once} from 'node:events';
import {createLoopbackTlsHost} from '../tls-host.mjs';
import {createTestCertificates} from './test-certificates.mjs';

const root = (process.env.AXIOM_P1_49_DIR || process.cwd() + '/packages/axiom-mcp/src');
test('mutual TLS binds verified certificate identities and persists explicit revocation', {skip:!root}, async () => {
  const require = createRequire(`${root}/package.json`), {WebSocket,WebSocketServer} = require('ws');
  const {load,cleanup} = createTestCertificates();
  const credentials = {key:load('server.key'),cert:load('server.crt'),ca:load('ca.crt')};
  let saved = {version:1,devices:[]}, peerResolve, host, failSave = false;
  const store = {load:async()=>structuredClone(saved), save:async value=>{if (failSave) throw Error('STORE_FAILED'); saved=structuredClone(value);}};
  const events = [];
  const rpc = {enableTrustedTransport:policy => ({
    register(handle,registration) {
      assert.equal(policy.isLive(handle),true);
      assert.equal(policy.authorize(handle,registration,'register'),true);
      events.push(['register',policy.resolve(handle).peerId]);
      return {sessionId:registration.sessionId,canvasId:registration.canvasId,connectionId:'connection'};
    },
    disconnect:()=>{}, revokeDevice:peerId=>events.push(['revokeDevice',peerId]),
    revokeBoard:(_handle,target)=>events.push(['revokeBoard',target]), close:()=>{},
  })};
  const start = async () => {
    const peer = new Promise(resolve=>{peerResolve=resolve;});
    host = await createLoopbackTlsHost({credentials,store,WebSocketServer,rpc,onPeer:value=>peerResolve(value)});
    return {port:await host.listen(0),peer};
  };
  const open = async (port,name='a',options={}) => {
    const socket = new WebSocket(`wss://127.0.0.1:${port}/axiom`,{
      ca:load('ca.crt'),key:load(`${name}.key`),cert:load(`${name}.crt`),...options});
    await once(socket,'open'); return socket;
  };
  const registration = {sessionId:'s',canvasId:'a',generation:'1',capabilities:['scene.read']};
  try {
    let started = await start();
    await assert.rejects(open(started.port,'a',{servername:'wrong.example'}));
    await assert.rejects(open(started.port,'other'));
    let socket = await open(started.port), peer = await started.peer;
    assert.match(peer.peerId,/^[a-f0-9]{64}$/);
    assert.throws(()=>host.register(peer.handle,registration),/PEER_UNAVAILABLE/);
    await host.pair(peer.handle); await host.grantBoard(peer.handle,registration);
    assert.equal(host.register(peer.handle,registration).canvasId,'a');
    assert.throws(()=>host.register(peer.handle,{...registration,canvasId:'b'}),/PEER_UNAVAILABLE/);
    await host.close(); socket.terminate();
    started = await start(); socket = await open(started.port); peer = await started.peer;
    assert.equal(host.register(peer.handle,registration).canvasId,'a');
    failSave = true;
    const failedRevoke = host.revokeBoard(peer.handle,registration);
    assert.throws(()=>host.register(peer.handle,registration),/PEER_UNAVAILABLE/);
    await assert.rejects(failedRevoke,/STORE_FAILED/); failSave = false;
    assert.throws(()=>host.register(peer.handle,registration),/PEER_UNAVAILABLE/);
    const resumed = new Promise(resolve=>{peerResolve=resolve;});
    socket = await open(started.port); peer = await resumed;
    await host.grantBoard(peer.handle,registration); host.register(peer.handle,registration);
    const peerId = peer.peerId, disconnected = once(socket,'close'); socket.close(); await disconnected;
    await host.revokePeer(peerId);
    await host.close(); socket.terminate();
    started = await start(); socket = await open(started.port); peer = await started.peer;
    assert.throws(()=>host.register(peer.handle,registration),/PEER_UNAVAILABLE/);
    await host.close(); socket.terminate();
    started = await start(); socket = await open(started.port,'b'); peer = await started.peer;
    assert.throws(()=>host.register(peer.handle,registration),/PEER_UNAVAILABLE/);
    assert.ok(events.some(event=>event[0] === 'revokeDevice'));
    assert.ok(events.some(event=>event[0] === 'revokeBoard'));
    socket.terminate();
  } finally {if (host) await host.close();cleanup();}
});
