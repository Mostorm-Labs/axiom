// Real P0 registry and WebSocket transport, simulated Agent/Controller result.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { once } from 'node:events';
import WebSocket from 'ws';
import { LiveRpcServer } from '../dist/live-rpc.js';

const fixture = JSON.parse(await readFile(new URL('../../../verification/command-contract/cases.json', import.meta.url)));
test('shared W0 live vectors preserve partial outcomes and fence retry', async () => {
  assert.equal(fixture.contractVersion, '0.1.0');
  const origin = 'http://localhost:5173';
  const token = 'test-credential-never-used-in-production';
  const rpc = new LiveRpcServer(token, new Set([origin]));
  const port = await rpc.listen(0);
  const ws = new WebSocket(`ws://127.0.0.1:${port}/`, { origin });
  try {
    await once(ws, 'open');
    const registered = once(ws, 'message');
    ws.send(JSON.stringify({jsonrpc:'2.0', id:'r', method:'session.register', params:{protocol:'axiom-live/1', token, sessionId:'session', canvasId:'canvas', generation:'g1', capabilities:['scene.read','scene.patch']}}));
    const [message] = await registered;
    const target = {sessionId:'session', canvasId:'canvas', connectionId:JSON.parse(message.toString()).result.connectionId};
    assert.throws(() => rpc.call(target, 'scene.patchAtomic', {}), /LIVE_CAPABILITY_UNSUPPORTED/);
    const reading = once(ws, 'message');
    const read = rpc.call(target, 'scene.read');
    const [readMessage] = await reading;
    ws.send(JSON.stringify({jsonrpc:'2.0', id:JSON.parse(readMessage.toString()).id, result:{scene:{version:1,objects:[]}, basis:fixture.liveVector.basis}}));
    assert.deepEqual((await read).basis, fixture.liveVector.basis);
    const patching = once(ws, 'message');
    const patch = rpc.call(target, 'scene.patch', {basis:fixture.liveVector.basis, changes:[]});
    const [patchMessage] = await patching;
    ws.send(JSON.stringify({jsonrpc:'2.0', id:JSON.parse(patchMessage.toString()).id, result:fixture.liveVector.partial}));
    assert.deepEqual(await patch, fixture.liveVector.partial);
    assert.throws(() => rpc.call(target, 'scene.patch', {basis:fixture.liveVector.basis,changes:[]}), /LIVE_READ_REQUIRED_NOT_DISPATCHED/);
  } finally { ws.terminate(); await rpc.close(); }
});
