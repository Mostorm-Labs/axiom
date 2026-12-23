import {test} from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes, randomUUID} from 'node:crypto';
import {pathToFileURL} from 'node:url';
import WebSocket from 'ws';

// Optional adapter exports createHarness({token,origin}) and the same interface
// as mock-server.mjs. Use an isolated built candidate, never a dirty worktree.
const source = process.env.AXIOM_P0_RPC_ADAPTER ? pathToFileURL(process.env.AXIOM_P0_RPC_ADAPTER).href : new URL('./mock-server.mjs', import.meta.url).href;
const {createHarness} = await import(source);
const token = randomBytes(32).toString('hex'), origin = 'http://127.0.0.1:49123';
const capabilities = ['scene.read', 'scene.import', 'scene.patch', 'scene.screenshot'];
function event(socket, name) { return new Promise(resolve => socket.once(name, resolve)); }
async function connect(url, socketOrigin = origin) {
  const socket = new WebSocket(url, {origin: socketOrigin, handshakeTimeout: 3000});
  await new Promise((resolve, reject) => { socket.once('open', resolve); socket.once('error', reject); });
  return socket;
}
async function register(socket, options = {}) {
  const result = event(socket, 'message');
  socket.send(JSON.stringify({jsonrpc: '2.0', id: 'registration', method: 'session.register', params: {protocol: 'axiom-live/1', token, sessionId: 's1', canvasId: 'c1', generation: randomUUID(), capabilities, ...options}}));
  return JSON.parse((await result).toString()).result.connectionId;
}
function assertCode(code) { return err => err?.code === code; }
const target = connectionId => ({sessionId: 's1', canvasId: 'c1', connectionId});
async function prime(server,socket,selected,basis) {
  const incoming=event(socket,'message');
  const pending=server.call(selected,'scene.read');
  const request=JSON.parse((await incoming).toString());
  assert.equal(request.method,'scene.read');
  socket.send(JSON.stringify({jsonrpc:'2.0',id:request.id,result:{basis}}));
  assert.deepEqual(await pending,{basis});
}

test('authentication, isolation, replacement, revocation and no replay after unknown write', {timeout: 10000}, async () => {
  const server = await createHarness({token, origin});
  const sockets = [];
  try {
    await assert.rejects(connect(server.url, 'http://attacker.invalid'));
    await assert.rejects(connect(server.url, 'null'));
    await assert.rejects(new Promise((resolve, reject) => {
      const socket = new WebSocket(server.url, {handshakeTimeout: 3000});
      socket.once('open', resolve); socket.once('error', reject);
    }));
    const bad = await connect(server.url); sockets.push(bad);
    const badClosed = event(bad, 'close');
    bad.send(JSON.stringify({jsonrpc: '2.0', id: 1, method: 'session.register', params: {protocol: 'axiom-live/1', token: 'invalid', sessionId: 's1', canvasId: 'c1', generation: 'g', capabilities}}));
    await badClosed;
    const first = await connect(server.url); sockets.push(first);
    const firstId = await register(first);
    assert.deepEqual(server.targets(), [target(firstId)]);
    assert.throws(() => server.call({...target(firstId), canvasId: 'foreign'}, 'scene.read'), assertCode(-32002));
    assert.throws(() => server.call({...target(firstId), sessionId: 'foreign'}, 'scene.read'), assertCode(-32002));
    assert.throws(() => server.call(target(firstId), 'scene.patchAtomic'), assertCode(-32003));
    const closed = event(first, 'close');
    const second = await connect(server.url); sockets.push(second);
    const secondId = await register(second);
    await closed;
    assert.notEqual(secondId, firstId);
    assert.throws(() => server.call(target(firstId), 'scene.read'), assertCode(-32002));
    const basis = {owner: 'opaque', stamp: '18446744073709551615'};
    await prime(server,second,target(secondId),basis);
    const received = event(second, 'message');
    const pending = server.call(target(secondId), 'scene.patch', {basis, changes: []});
    const rejected = assert.rejects(pending, assertCode(-32006));
    const request = JSON.parse((await received).toString());
    assert.equal(request.method, 'scene.patch');
    assert.deepEqual(request.params, {target: target(secondId), basis, changes: []});
    second.terminate();
    await rejected;
    const third = await connect(server.url); sockets.push(third);
    const thirdId = await register(third);
    let count = 0;
    third.on('message', raw => {
      const message = JSON.parse(raw.toString()); count++;
      assert.equal(message.method, 'scene.read');
      third.send(JSON.stringify({jsonrpc: '2.0', id: message.id, result: {basis}}));
    });
    assert.deepEqual(await server.call(target(thirdId), 'scene.read'), {basis});
    assert.equal(count, 1, 'only the deliberately issued fresh read reached the new connection');
    server.revoke(target(thirdId));
    assert.throws(() => server.call(target(thirdId), 'scene.read'), assertCode(-32002));
    const denied = await connect(server.url); sockets.push(denied);
    const deniedClosed = event(denied, 'close');
    denied.send(JSON.stringify({jsonrpc: '2.0', id: 1, method: 'session.register', params: {protocol: 'axiom-live/1', token, sessionId: 's1', canvasId: 'c1', generation: 'g2', capabilities}}));
    await deniedClosed;
  } finally { for (const socket of sockets) socket.terminate(); await server.close(); }
});

test('revocation during an admitted write gives an unknown outcome and denies later calls', {timeout: 10000}, async () => {
  const server = await createHarness({token, origin});
  const socket = await connect(server.url);
  try {
    const connectionId = await register(socket);
    await prime(server,socket,target(connectionId),{complete:true});
    const received = event(socket, 'message');
    const pending = server.call(target(connectionId), 'scene.patch', {basis: {complete: true}, changes: []});
    const rejected = assert.rejects(pending, assertCode(-32006));
    assert.equal(JSON.parse((await received).toString()).method, 'scene.patch');
    server.revoke(target(connectionId));
    await rejected;
    assert.throws(() => server.call(target(connectionId), 'scene.read'), assertCode(-32002));
  } finally { socket.terminate(); await server.close(); }
});
