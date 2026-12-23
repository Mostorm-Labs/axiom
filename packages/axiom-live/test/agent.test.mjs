import test from 'node:test';
import assert from 'node:assert/strict';
import {createLiveAgent} from '../index.mjs';

class Socket {
  static all = [];
  constructor(url) { this.url = url; this.sent = []; Socket.all.push(this); }
  send(value) { this.sent.push(JSON.parse(value)); }
  close() { this.closed = true; this.onclose?.(); }
  open() { this.onopen(); }
  receive(value) { this.onmessage({data: JSON.stringify(value)}); }
}
const tick = () => new Promise(resolve => setTimeout(resolve, 0));
function setup(overrides = {}, options = {}) {
  Socket.all = [];
  const calls = [];
  const controller = {
    exportSceneJson: async () => { calls.push('read'); return {basis:{complete:'basis'},scene:{}}; },
    importSceneJson: async (scene, options) => { calls.push(['import', scene, options]); return {status:'failed', results:[{status:'applied'}], failed:{outcome:'unknown'}, remainingFrom:1}; },
    applyScenePatch: async (changes, options) => { calls.push(['patch', changes, options]); return {status:'applied'}; },
    exportImage: async () => ({bytes:new Uint8Array([1, 2, 3]), mimeType:'image/png', width:2, height:3, generation:'9'}),
    ...overrides,
  };
  let generation = 0;
  const agent = createLiveAgent({controller, sessionId:'s', canvasId:'c', WebSocket:Socket, reconnectDelay:1, newGeneration:() => `g${++generation}`, ...options});
  return {agent,calls};
}
function register(agent) {
  agent.start({url:'ws://127.0.0.1:8765',token:'secret'});
  const socket = Socket.all.at(-1); socket.open();
  const {capabilities, ...registration} = socket.sent[0].params;
  assert.deepEqual(registration, {protocol:'axiom-live/1',token:'secret',sessionId:'s',canvasId:'c',generation:'g1'});
  assert.deepEqual(capabilities.slice(0,4), ['scene.read','scene.import','scene.patch','scene.screenshot']);
  socket.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'conn'}});
  return socket;
}
const request = (socket, id, method, extra = {}, target = {sessionId:'s',canvasId:'c',connectionId:'conn'}) => socket.receive({jsonrpc:'2.0',id,method,params:{target,...extra}});
const response = (socket, id) => socket.sent.find(item => item.id === id);

test('explicit grant, target isolation, screenshot, partial results and fresh basis after unknown', async () => {
  const {agent,calls} = setup();
  assert.equal(agent.state, 'stopped'); assert.equal(Socket.all.length, 0);
  assert.throws(() => agent.start({url:'ws://example.com',token:'secret'}), /LOOPBACK/);
  const socket = register(agent); assert.equal(agent.state, 'connected');
  request(socket, 1, 'scene.read', {}, {sessionId:'s',canvasId:'other',connectionId:'conn'});
  request(socket, 2, 'scene.patch', {basis:{},changes:[]});
  request(socket, 3, 'scene.read');
  request(socket, 4, 'scene.import', {basis:{complete:'basis'},scene:{objects:[]}});
  request(socket, 5, 'scene.patch', {basis:{complete:'basis'},changes:[]});
  request(socket, 6, 'scene.screenshot');
  await tick();
  assert.equal(response(socket,1).error.code,-32002);
  assert.equal(response(socket,2).error.code,-32006);
  assert.equal(response(socket,4).result.failed.outcome,'unknown');
  assert.equal(response(socket,5).error.code,-32006);
  assert.deepEqual(response(socket,6).result,{mimeType:'image/png',data:'AQID',width:2,height:3,generation:'9'});
  assert.deepEqual(calls,['read',['import',{objects:[]},{basis:{complete:'basis'}}]]);
  agent.stop(); assert.equal(agent.state,'stopped'); assert.ok(socket.closed);
});

test('reconnect changes generation and rejects old connection, never replays writes', async () => {
  const {agent,calls} = setup(); const first = register(agent);
  request(first,1,'scene.read'); await tick();
  first.close(); await new Promise(resolve => setTimeout(resolve,10));
  const second = Socket.all.at(-1); assert.notEqual(second,first); second.open();
  assert.equal(second.sent[0].params.generation,'g2');
  second.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'new'}});
  request(second,2,'scene.read'); await tick(); assert.equal(response(second,2).error.code,-32002);
  request(second,3,'scene.patch',{basis:{},changes:[]},{sessionId:'s',canvasId:'c',connectionId:'new'}); await tick();
  assert.equal(response(second,3).error.code,-32006); assert.deepEqual(calls,['read']); agent.stop();
});

test('revocation prevents queued calls while admitted operation may finish', async () => {
  let finish;
  const {agent,calls} = setup({exportSceneJson:() => new Promise(resolve => { finish = resolve; })});
  const socket = register(agent); request(socket,1,'scene.read'); await tick();
  request(socket,2,'scene.patch',{basis:{},changes:[]}); agent.stop(); finish({basis:{}}); await tick();
  assert.equal(response(socket,1),undefined); assert.equal(response(socket,2),undefined); assert.deepEqual(calls,[]);
});

test('atomic is advertised only when provided and partial conflict passes through', async () => {
  const partial = {status:'failed',results:[{status:'applied'}],failed:{code:'CONFLICT',outcome:'rejected'},remainingFrom:1};
  const {agent} = setup({applyScenePatchAtomic: async () => partial}, {atomicPatch:true}); const socket = register(agent);
  assert.ok(socket.sent[0].params.capabilities.includes('scene.patchAtomic'));
  request(socket,1,'scene.read'); request(socket,2,'scene.patchAtomic',{basis:{complete:'basis'},changes:[]}); await tick();
  assert.deepEqual(response(socket,2).result,partial); agent.stop();
});

test('SDK errors preserve safe conflict codes and require a new read', async () => {
  const {agent} = setup({applyScenePatch: async () => { throw Object.assign(new Error('private details'), {code:'SCENE_CONFLICT'}); }});
  const socket = register(agent);
  request(socket,1,'scene.read'); request(socket,2,'scene.patch',{basis:{},changes:[]});
  request(socket,3,'scene.patch',{basis:{},changes:[]}); await tick();
  assert.deepEqual(response(socket,2).error,{code:-32603,message:'SDK_ERROR',data:{sdkCode:'SCENE_CONFLICT'}});
  assert.equal(response(socket,3).error.code,-32006); agent.stop();
});

test('oversized screenshots are rejected', async () => {
  const {agent} = setup({exportImage: async () => ({bytes:new Uint8Array(8 * 1024 * 1024 + 1),mimeType:'image/png'})});
  const socket = register(agent); request(socket,1,'scene.screenshot'); await tick();
  assert.equal(response(socket,1).error.code,-32004); agent.stop();
});

test('a write interrupted by disconnect is never replayed and requires a read', async () => {
  let finish, writes = 0;
  const {agent} = setup({applyScenePatch: () => { writes++; return new Promise(resolve => { finish = resolve; }); }});
  const first = register(agent); request(first,1,'scene.read'); await tick();
  request(first,2,'scene.patch',{basis:{complete:'basis'},changes:[]}); await tick();
  first.close(); await new Promise(resolve => setTimeout(resolve,10));
  const second = Socket.all.at(-1); second.open(); second.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'new'}});
  request(second,3,'scene.patch',{basis:{complete:'basis'},changes:[]},{sessionId:'s',canvasId:'c',connectionId:'new'});
  finish({status:'applied'}); await tick();
  assert.equal(writes,1); assert.equal(response(first,2),undefined); assert.equal(response(second,3).error.code,-32006); agent.stop();
});
