import test from 'node:test';
import assert from 'node:assert/strict';
import {createLiveAgent} from '../../../../packages/axiom-live/index.mjs';
import {createWindowsLiveHost} from '../host.mjs';

class Socket {
  static all = [];
  constructor(url) { this.url = url; this.sent = []; this.readyState = 0; Socket.all.push(this); }
  open() { this.readyState = 1; this.onopen(); }
  send(value) { this.sent.push(JSON.parse(value)); }
  close() { this.readyState = 3; this.onclose?.(); }
  receive(value) { this.onmessage({data: JSON.stringify(value)}); }
}
const tick = () => new Promise(resolve => setTimeout(resolve, 0));
const response = (socket, id) => socket.sent.find(value => value.id === id);
const request = (socket, id, method, target, values = {}) => socket.receive({jsonrpc:'2.0',id,method,params:{target,...values}});
function setup() {
  Socket.all = [];
  let next = 0, scene = {version:1,objects:[]}, writes = 0;
  const basis = {documentId:'board', generation:'1', target:{viewEpoch:'42'}};
  const controller = {
    readBuildInfo: async () => ({features:{imageExport:1}}),
    exportSceneJson: async () => ({basis, scene}),
    importSceneJson: async input => { writes++; scene = input; return {status:'applied'}; },
    applyScenePatch: async () => { writes++; return {status:'applied'}; },
    exportImage: async () => ({mimeType:'image/png',bytes:new Uint8Array([1,2,3]),width:1,height:1,generation:'1'}),
  };
  const states = [];
  const host = createWindowsLiveHost({createAgent:options => createLiveAgent({...options,reconnectDelay:1}),
    newId:() => `id-${++next}`, WebSocket:Socket, onState:s => states.push(s)});
  return {host,controller,basis,states,writes:() => writes};
}
async function connect(host, controller) {
  await host.grantLoopback({controller,url:'ws://127.0.0.1:1234',token:'test-only'});
  const socket = Socket.all.at(-1); socket.open();
  await tick();
  const {sessionId, canvasId} = socket.sent[0].params;
  socket.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'first'}});
  return {socket,target:{sessionId,canvasId,connectionId:'first'}};
}

test('default off, explicit grant, target isolation, write readback and screenshot', async () => {
  const {host,controller,basis,writes} = setup();
  assert.equal(host.state,'stopped'); assert.equal(Socket.all.length,0);
  await assert.rejects(host.grantLoopback({controller,url:'wss://example.test',token:'x'}),/LOOPBACK/);
  const {socket,target} = await connect(host,controller);
  await assert.rejects(host.grantLoopback({controller,url:'ws://localhost:1',token:'x'}),/ALREADY_GRANTED/);
  request(socket,1,'scene.read',{...target,canvasId:'wrong'});
  request(socket,2,'scene.import',target,{basis,scene:{version:1,objects:[{id:'item'}]}});
  request(socket,3,'scene.read',target);
  request(socket,4,'scene.import',target,{basis,scene:{version:1,objects:[{id:'item'}]}});
  request(socket,5,'scene.read',target);
  request(socket,6,'scene.screenshot',target);
  await tick();
  assert.equal(response(socket,1).error.message,'TARGET_UNAVAILABLE');
  assert.equal(response(socket,2).error.message,'READ_REQUIRED');
  assert.equal(response(socket,4).result.status,'applied');
  assert.deepEqual(response(socket,5).result.scene.objects,[{id:'item'}]);
  assert.equal(response(socket,6).result.data,'AQID'); assert.equal(writes(),1);
  host.boardChanged(); assert.equal(host.target,null); assert.equal(socket.readyState,3);
  assert.equal(host.state,'stopped');
  const second = await connect(host,controller);
  assert.notDeepEqual(second.target,target);
  request(second.socket,7,'scene.read',target); await tick();
  assert.equal(response(second.socket,7).error.message,'TARGET_UNAVAILABLE');
  host.close();
});

test('disconnect creates a fresh connection and never replays an unknown write', async () => {
  const {host,controller,basis} = setup();
  let finish, writes = 0;
  controller.importSceneJson = () => { writes++; return new Promise(resolve => { finish = resolve; }); };
  const {socket,target} = await connect(host,controller);
  request(socket,1,'scene.read',target); await tick();
  request(socket,2,'scene.import',target,{basis,scene:{version:1,objects:[]}}); await tick();
  socket.close(); await new Promise(resolve => setTimeout(resolve,10));
  const next = Socket.all.at(-1); assert.notEqual(next,socket); next.open();
  await tick(); next.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'second'}});
  const target2 = {...target,connectionId:'second'};
  request(next,3,'scene.import',target2,{basis,scene:{version:1,objects:[]}});
  finish({status:'applied'}); await tick();
  assert.equal(response(socket,2),undefined); assert.equal(response(next,3).error.message,'READ_REQUIRED');
  assert.equal(writes,1); host.revoke(); assert.equal(next.readyState,3);
});

test('failed grants leave host stopped and revoke fences queued work', async () => {
  const {host,controller} = setup();
  await assert.rejects(host.grantLoopback({controller,url:'ws://127.0.0.1:1',token:''}),/TOKEN_REQUIRED/);
  assert.equal(Socket.all.length,0); assert.equal(host.state,'stopped');
  let finish;
  controller.exportSceneJson = () => new Promise(resolve => { finish = resolve; });
  const {socket,target} = await connect(host,controller);
  request(socket,1,'scene.read',target); await tick();
  request(socket,2,'scene.patch',target,{basis:{},changes:[]});
  host.revoke(); finish({basis:{}}); await tick();
  assert.equal(response(socket,1),undefined); assert.equal(response(socket,2),undefined);
  assert.equal(host.state,'stopped');
});

test('screenshot is advertised only when the controller reports support', async () => {
  for (const readBuildInfo of [async () => ({features:{imageExport:0}}), async () => {throw Error('unavailable');}]) {
    const {host,controller} = setup(); controller.readBuildInfo = readBuildInfo;
    const {socket} = await connect(host,controller);
    assert.equal(socket.sent[0].params.capabilities.includes('scene.screenshot'),false);
    host.close();
  }
});

test('revocation while discovering capabilities prevents connection', async () => {
  const {host,controller} = setup(); let finish;
  controller.readBuildInfo = () => new Promise(resolve => {finish=resolve;});
  const pending = host.grantLoopback({controller,url:'ws://127.0.0.1:1',token:'test-only'});
  host.revoke(); finish({features:{imageExport:1}});
  await assert.rejects(pending,/GRANT_CANCELLED/);
  assert.equal(Socket.all.length,0); assert.equal(host.state,'stopped');
});

test('a pending call cannot cross a board switch or a replacement surface', async () => {
  const {host,controller} = setup();
  let active = true;
  const mount = {documentId:'board',surface:{available:true},
    target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'}};
  controller.readState = async () => mount;
  await host.grantLoopback({controller,url:'ws://127.0.0.1:1234',token:'test-only',isCurrent:()=>active});
  const socket = Socket.all.at(-1);
  socket.open();
  await tick();
  const {sessionId,canvasId} = socket.sent[0].params;
  const target = {sessionId,canvasId,connectionId:'first'};
  socket.receive({jsonrpc:'2.0',id:'register',result:{connectionId:target.connectionId}});
  let resolveState;
  controller.readState = () => new Promise(resolve => { resolveState = resolve; });
  request(socket,1,'scene.read',target);
  await tick();
  active = false;
  resolveState(mount);
  await tick();
  assert.equal(response(socket,1),undefined);
  assert.equal(socket.readyState,3);

  active = true;
  controller.readState = async () => mount;
  await host.grantLoopback({controller,url:'ws://127.0.0.1:1234',token:'test-only',isCurrent:()=>active});
  const replacement = Socket.all.at(-1);
  replacement.open();
  await tick();
  const ids = replacement.sent[0].params;
  replacement.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'second'}});
  controller.readState = async () => ({...mount,target:{...mount.target,attachmentEpoch:'5'}});
  request(replacement,2,'scene.read',{sessionId:ids.sessionId,canvasId:ids.canvasId,connectionId:'second'});
  await tick();
  assert.equal(response(replacement,2),undefined);
  assert.equal(host.target,null);
  assert.equal(replacement.readyState,3);
});
