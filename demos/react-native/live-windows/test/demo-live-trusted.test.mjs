import test from 'node:test';
import assert from 'node:assert/strict';
import {createTrustedDemoAgent} from '../../src/demo-live-trusted.mjs';

class Socket {
  constructor() {this.readyState=0;this.sent=[];}
  open() {this.readyState=1;this.onopen();}
  send(raw) {this.sent.push(JSON.parse(raw));}
  receive(message) {this.onmessage({data:JSON.stringify(message)});}
  close() {this.readyState=3;this.onclose?.();}
}
const tick = () => new Promise(resolve=>setTimeout(resolve,0));
function setup(overrides = {},options = {}) {
  let next = 0, current, writes = 0;
  const controller = {readBuildInfo:async()=>({features:{imageExport:1}}),
    exportSceneJson:async()=>({basis:{generation:'1'},scene:{version:1,objects:[]}}),
    importSceneJson:async()=>{writes++;return {status:'applied'};},
    applyScenePatch:async()=>{writes++;return {status:'applied'};},
    exportImage:async()=>({mimeType:'image/png',bytes:new Uint8Array([1,2,3]),width:1,height:1,generation:'1'}),
    ...overrides};
  const agent = createTrustedDemoAgent({controller,sessionId:'s',canvasId:'c',newId:()=>`id-${++next}`,
    openVerifiedSocket:async()=>{current=new Socket();return current;},...options});
  return {agent,socket:()=>current,writes:()=>writes};
}
const request = (socket,id,method,target,extra={}) => socket.receive({jsonrpc:'2.0',id,method,params:{target,...extra}});
const response = (socket,id) => socket.sent.find(value=>value.id===id && !value.method);
async function connect(agent,socket,connectionId='conn') {
  await agent.start(); const ws = socket(); ws.open(); await tick();
  const registration = ws.sent[0];
  assert.equal(registration.method,'session.register');
  assert.equal(registration.params.protocol,'axiom-live-trusted/1');
  assert.equal(Object.hasOwn(registration.params,'token'),false);
  ws.receive({jsonrpc:'2.0',id:registration.id,result:{protocol:'axiom-live-trusted/1',connectionId}});
  return ws;
}

test('registration, explicit target, write readback and screenshot use Controller', async () => {
  const {agent,socket,writes} = setup(); assert.equal(agent.state,'stopped');
  const ws = await connect(agent,socket), target = agent.target;
  request(ws,1,'scene.read',{...target,canvasId:'foreign'});
  request(ws,2,'scene.patch',target,{basis:{generation:'1'},changes:[]});
  request(ws,3,'scene.read',target);
  request(ws,4,'scene.patch',target,{basis:{generation:'1'},changes:[]});
  request(ws,5,'scene.screenshot',target); await tick();
  assert.equal(response(ws,1).error.message,'TARGET_UNAVAILABLE');
  assert.equal(response(ws,2).error.message,'READ_REQUIRED');
  assert.equal(response(ws,4).result.status,'applied');
  assert.equal(response(ws,5).result.data,'AQID'); assert.equal(writes(),1);
  agent.stop(); assert.equal(ws.readyState,3);
});

test('reject, unexpected pre-confirmation frame, and registration timeout fail closed', async () => {
  for (const frame of [
    {jsonrpc:'2.0',id:'id-2',error:{code:-32002,message:'REGISTRATION_REJECTED'}},
    {jsonrpc:'2.0',id:1,method:'scene.read',params:{}},
    {jsonrpc:'2.0',id:'id-2',result:{protocol:'axiom-live-trusted/1',connectionId:'c',extra:true}},
  ]) {
    const {agent,socket} = setup();await agent.start();const ws=socket();ws.open();await tick();
    ws.receive(frame);assert.equal(agent.state,'disconnected');assert.equal(ws.readyState,3);
  }
  const {agent,socket} = setup({}, {registrationTimeoutMs:5});
  await agent.start();socket().open();await new Promise(resolve=>setTimeout(resolve,15));
  assert.equal(agent.state,'disconnected');assert.equal(agent.target,null);
});

test('disconnect and reconnect never replay in-flight write or accept old connection', async () => {
  let finish,writes = 0;
  const {agent,socket} = setup({importSceneJson:()=>{writes++;return new Promise(resolve=>{finish=resolve;});}});
  const first = await connect(agent,socket), old = agent.target;
  request(first,1,'scene.read',old);await tick();
  request(first,2,'scene.import',old,{basis:{generation:'1'},scene:{version:1,objects:[]}});await tick();
  first.close();const next = await connect(agent,socket,'next');
  request(next,3,'scene.read',old);
  request(next,4,'scene.patch',agent.target,{basis:{generation:'1'},changes:[]});
  finish({status:'applied'});await tick();
  assert.equal(response(first,2),undefined);assert.equal(response(next,3).error.message,'TARGET_UNAVAILABLE');
  assert.equal(response(next,4).error.message,'READ_REQUIRED');assert.equal(writes,1);
  assert.notEqual(first.sent[0].params.generation,next.sent[0].params.generation);agent.stop();
});

test('duplicate requests disconnect and absent screenshot capability is not advertised', async () => {
  const {agent,socket} = setup({readBuildInfo:async()=>({features:{imageExport:0}})});
  const ws = await connect(agent,socket), target = agent.target;
  assert.equal(ws.sent[0].params.capabilities.includes('scene.screenshot'),false);
  request(ws,1,'scene.read',target);await tick();request(ws,1,'scene.read',target);
  assert.equal(agent.state,'disconnected');assert.equal(ws.readyState,3);
});

test('oversized Controller response closes before writing to the socket', async () => {
  const {agent,socket} = setup({exportSceneJson:async()=>({basis:{},scene:'x'.repeat(12*1024*1024)})});
  const ws=await connect(agent,socket);request(ws,1,'scene.read',agent.target);await tick();
  assert.equal(agent.state,'disconnected');assert.equal(response(ws,1),undefined);
});
