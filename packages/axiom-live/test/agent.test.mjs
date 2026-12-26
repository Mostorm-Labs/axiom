import test from 'node:test';
import assert from 'node:assert/strict';
import {createLiveAgent} from '../index.mjs';

class Socket {
  static all = [];
  constructor(url) { this.url = url; this.sent = []; this.readyState = 0; Socket.all.push(this); }
  send(value) { this.sent.push(JSON.parse(value)); }
  close() { this.closed = true; this.readyState = 3; this.onclose?.(); }
  open() { this.readyState = 1; this.onopen(); }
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

test('canonical hierarchy query filters without losing parent or selection identity',async()=>{
  const basis={owner:'1'.repeat(32),documentId:'2'.repeat(32),target:{runtimeEpoch:'1',viewId:'1',viewEpoch:'1',attachmentEpoch:'1'},generation:'7'};
  const parent='3'.repeat(32),child='4'.repeat(32),other='5'.repeat(32);
  const objects=[{objectId:parent,parentId:null,kind:'group',transform:[1,0,0,1,2,3],selected:false},
    {objectId:child,parentId:parent,kind:'shape',transform:[1,0,0,1,4,5],selected:true},
    {objectId:other,parentId:null,kind:'shape',transform:[1,0,0,1,0,0],selected:false}];
  let generation='7';
  const {agent}=setup({readBuildInfo:()=>({features:{objectHierarchy:1}}),readSceneBasis:async()=>({...basis,generation}),readObjectHierarchy:async()=>({generation:'7',selectionRevision:'9',objects})});
  const socket=register(agent);assert(socket.sent[0].params.capabilities.includes('document.query'));
  request(socket,1,'document.query',{filter:{parentId:parent,kind:'shape',selected:true}});await tick();
  assert.deepEqual(response(socket,1).result,{basis,selectionRevision:'9',objects:[objects[1]]});
  request(socket,2,'document.query',{filter:{objectId:child}});await tick();assert.deepEqual(response(socket,2).result.objects,[objects[1]]);
  request(socket,3,'document.query',{filter:{parentId:null}});await tick();assert.deepEqual(response(socket,3).result.objects,[objects[0],objects[2]]);
  request(socket,4,'document.query',{filter:{unknown:1}});await tick();assert.equal(response(socket,4).error.code,-32602);
  generation='8';request(socket,5,'document.query',{filter:{}});await tick();assert.equal(response(socket,5).error.code,-32006);
  agent.stop();
});

test('hierarchy capability requires matching engine feature',()=>{
  const {agent}=setup({readBuildInfo:()=>({features:{}}),readSceneBasis:()=>({}),readObjectHierarchy:()=>({})});
  const socket=register(agent);assert(!socket.sent[0].params.capabilities.includes('document.query'));agent.stop();
});

test('project writes require a fresh complete basis and do not replay stale commands',async()=>{
  const basis={owner:'1'.repeat(32),documentId:'2'.repeat(32),target:{runtimeEpoch:'1',viewId:'1',viewEpoch:'1',attachmentEpoch:'1'},generation:'7'};
  let current=structuredClone(basis),calls=0;
  const {agent}=setup({readSceneBasis:async()=>structuredClone(current),readSceneIndex:async()=>({generation:current.generation,objects:[]}),resources:{list:async()=>({revision:'0',binding:'1',entries:[]})},createShape:async input=>{calls++;return {objectId:input.objectId,commit:{ordinal:'1'}};}});
  const socket=register(agent),shape={objectId:'3'.repeat(32),kind:'rectangle',bounds:{x:1,y:2,width:3,height:4}};
  assert(socket.sent[0].params.capabilities.includes('document.createShape'));
  request(socket,1,'document.createShape',{basis,shape});await tick();assert.equal(response(socket,1).error.code,-32006);
  request(socket,2,'document.basis');await tick();assert.deepEqual(response(socket,2).result.basis,basis);
  current.generation='8';request(socket,3,'document.createShape',{basis,shape});await tick();assert.equal(response(socket,3).error.code,-32006);assert.equal(calls,0);
  request(socket,4,'document.createShape',{basis,shape});await tick();assert.equal(response(socket,4).error.code,-32006);
  request(socket,5,'document.basis');await tick();request(socket,6,'document.createShape',{basis:current,shape});await tick();
  assert.equal(response(socket,6).result.objectId,shape.objectId);assert.equal(calls,1);
  request(socket,7,'document.createShape',{basis:current,shape});await tick();assert.equal(response(socket,7).error.code,-32006);assert.equal(calls,1);
  agent.stop();
});

test('hierarchical projects expose a fenced basis without pretending to enumerate the index',async()=>{
  const basis={owner:'1'.repeat(32),documentId:'2'.repeat(32),target:{runtimeEpoch:'1',viewId:'1',viewEpoch:'1',attachmentEpoch:'1'},generation:'7'};
  let calls=0;
  const {agent}=setup({readSceneBasis:async()=>basis,readSceneIndex:async()=>{throw Object.assign(Error('UNSUPPORTED'),{code:'UNSUPPORTED'});},
    queryObjects:async()=>({generation:'7',objects:[{objectId:'4'.repeat(32),kind:'image',bounds:[0,0,1,1]}]}),
    resources:{list:async()=>({revision:'0',binding:'1',entries:[]})},createShape:async input=>{calls++;return {objectId:input.objectId,commit:{ordinal:'1'}};}});
  const socket=register(agent),shape={objectId:'3'.repeat(32),kind:'rectangle',bounds:{x:1,y:2,width:3,height:4}};
  request(socket,1,'document.basis');await tick();
  assert.deepEqual(response(socket,1).result,{basis,index:null,indexStatus:'unsupported',visibleIndex:{generation:'7',objects:[{objectId:'4'.repeat(32),kind:'image'}]},resources:{revision:'0',binding:'1',entries:[]}});
  request(socket,2,'document.createShape',{basis,shape});await tick();assert.equal(response(socket,2).result.objectId,shape.objectId);assert.equal(calls,1);
  request(socket,3,'document.createShape',{basis,shape});await tick();assert.equal(response(socket,3).error.code,-32006);assert.equal(calls,1);agent.stop();
});

test('project writer rechecks the gateway grant after an admitted call',async()=>{
  const basis={owner:'1'.repeat(32),documentId:'2'.repeat(32),target:{runtimeEpoch:'1',viewId:'1',viewEpoch:'1',attachmentEpoch:'1'},generation:'1'};
  let allowed=true,finish,calls=0;
  const commands={register:()=>()=>{},execute:async()=>({})};
  const {agent}=setup({readSceneBasis:async()=>basis,readSceneIndex:async()=>({generation:basis.generation,objects:[]}),resources:{list:async()=>({revision:'0',binding:'1',entries:[]})},createShape:async()=>{calls++;return new Promise(r=>finish=r);}}, {commands,authorize:()=>allowed});
  agent.start({url:'ws://127.0.0.1:8765',token:'secret',gateway:true});const socket=Socket.all.at(-1);socket.open();
  socket.receive({jsonrpc:'2.0',id:'authenticate',result:{authenticated:true}});
  socket.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'conn',protocol:'axiom-live-trusted/1'}});
  request(socket,1,'document.basis');await tick();
  request(socket,2,'document.createShape',{basis,shape:{objectId:'3'.repeat(32),kind:'rectangle',bounds:{x:1,y:2,width:3,height:4}}});await tick();
  assert.equal(calls,1);allowed=false;finish({objectId:'3'.repeat(32),commit:{}});await tick();
  assert.equal(response(socket,2).error.code,-32001);assert.equal(calls,1);agent.stop();
});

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
  const {agent} = setup({readBuildInfo: () => ({features:{scenePatchAtomic:1}}), applyScenePatchAtomic: async () => partial}); const socket = register(agent);
  assert.ok(socket.sent[0].params.capabilities.includes('scene.patchAtomic'));
  request(socket,1,'scene.read'); request(socket,2,'scene.patchAtomic',{basis:{complete:'basis'},changes:[]}); await tick();
  assert.deepEqual(response(socket,2).result,partial); agent.stop();
});

test('atomic feature and method are both required, regardless of host option', async () => {
  for (const overrides of [
    {applyScenePatchAtomic:async()=>({status:'applied'})},
    {readBuildInfo:()=>({features:{scenePatchAtomic:0}}), applyScenePatchAtomic:async()=>({status:'applied'})},
    {readBuildInfo:()=>({features:{scenePatchAtomic:1}})},
    {readBuildInfo:()=>{throw Error('unavailable');},applyScenePatchAtomic:async()=>({status:'applied'})},
  ]) {
    const {agent}=setup(overrides, {atomicPatch:true});const socket=register(agent);
    assert.equal(socket.sent[0].params.capabilities.includes('scene.patchAtomic'),false);
    request(socket,1,'scene.patchAtomic',{basis:{},changes:[]});await tick();assert.equal(response(socket,1).error.code,-32003);agent.stop();
  }
});

test('async Controller capability discovery waits for authorization and honors stop', async () => {
  let resolve,reads=0;
  const {agent}=setup({readBuildInfo:()=>{reads++;return new Promise(r=>{resolve=r;});},applyScenePatchAtomic:async()=>({status:'noChange'})});
  assert.equal(reads,0);agent.start({url:'ws://127.0.0.1:8765',token:'secret'});
  const socket=Socket.all.at(-1);socket.open();assert.equal(reads,1);assert.equal(socket.sent.length,0);
  agent.stop();resolve({features:{scenePatchAtomic:1}});await tick();assert.equal(socket.sent.length,0);
});

test('async Controller advertises atomic and an interrupted write is not replayed', async () => {
  let finish, writes=0;
  const {agent}=setup({readBuildInfo:async()=>({features:{scenePatchAtomic:1}}),applyScenePatchAtomic:()=>{writes++;return new Promise(r=>{finish=r;});}});
  agent.start({url:'ws://127.0.0.1:8765',token:'secret'});const first=Socket.all.at(-1);first.open();await tick();
  assert.ok(first.sent[0].params.capabilities.includes('scene.patchAtomic'));
  first.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'conn'}});request(first,1,'scene.read');await tick();
  request(first,2,'scene.patchAtomic',{basis:{full:'basis'},changes:[]});await tick();first.close();await new Promise(r=>setTimeout(r,10));
  const second=Socket.all.at(-1);second.open();await tick();second.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'new'}});
  request(second,3,'scene.patchAtomic',{basis:{full:'basis'},changes:[]},{sessionId:'s',canvasId:'c',connectionId:'new'});
  finish({status:'applied'});await tick();assert.equal(writes,1);assert.equal(response(first,2),undefined);assert.equal(response(second,3).error.code,-32006);agent.stop();
});

test('atomic noChange and rejection preserve the basis and consume the read', async () => {
  const basis={owner:'opaque',documentId:'0123456789abcdef0123456789abcdef',target:{viewId:'1',runtimeEpoch:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'42'};
  const value={status:'noChange',basis,generation:'42',results:[]};let calls=0,received;
  const {agent}=setup({readBuildInfo:()=>({features:{scenePatchAtomic:1}}),applyScenePatchAtomic:async(changes,options)=>{calls++;received={changes,options};if(calls===2)throw Object.assign(new Error('unsupported'),{code:'UNSUPPORTED_ATOMIC'});return value;}});
  const socket=register(agent);request(socket,1,'scene.read');request(socket,2,'scene.patchAtomic',{basis,changes:[]});await tick();
  assert.deepEqual(response(socket,2).result,value);assert.deepEqual(received,{changes:[],options:{basis}});
  request(socket,3,'scene.patchAtomic',{basis,changes:[]});await tick();assert.equal(response(socket,3).error.code,-32006);assert.equal(calls,1);
  request(socket,4,'scene.read');request(socket,5,'scene.patchAtomic',{basis,changes:[]});await tick();assert.equal(response(socket,5).error.data.sdkCode,'UNSUPPORTED_ATOMIC');
  request(socket,6,'scene.patchAtomic',{basis,changes:[]});await tick();assert.equal(response(socket,6).error.code,-32006);assert.equal(calls,2);agent.stop();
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

test('a duplicate in-flight request closes the connection without a second SDK call', async () => {
  let finish, writes = 0;
  const {agent} = setup({applyScenePatch: () => { writes++; return new Promise(resolve => { finish = resolve; }); }}, {reconnectDelay:10000});
  const socket = register(agent); request(socket,'r','scene.read'); await tick();
  request(socket,1,'scene.patch',{basis:{},changes:[]}); await tick();
  request(socket,1,'scene.patch',{basis:{},changes:[]});
  assert.equal(socket.closed,true); finish({status:'applied'}); await tick();
  assert.equal(writes,1); assert.equal(response(socket,1),undefined); agent.stop();
});

test('a duplicate settled ID, including a rate-limited ID, closes without replay', async () => {
  let writes=0; const {agent} = setup({applyScenePatch:async()=>{ writes++; return {status:'applied'}; }}, {reconnectDelay:10000});
  const socket=register(agent); request(socket,'read','scene.read'); request(socket,1,'scene.patch',{basis:{},changes:[]}); await tick();
  request(socket,1,'scene.patch',{basis:{},changes:[]}); await tick();
  assert.equal(writes,1); assert.equal(socket.closed,true); agent.stop();
  const next=setup({}, {reconnectDelay:10000});const s=register(next.agent);
  for(let i=0;i<121;i++) request(s,i,'scene.read');
  assert.equal(response(s,120).error.code,-32004);
  request(s,120,'scene.patch',{basis:{},changes:[]});assert.equal(s.closed,true);next.agent.stop();
});

test('bounded request IDs close the connection rather than forgetting an old ID', async () => {
  const {agent} = setup({}, {reconnectDelay:10000}); const socket = register(agent);
  for(let i=0;i<4096;i++) request(socket,i,'scene.read');
  assert.equal(socket.closed,undefined);
  request(socket,4096,'scene.read'); assert.equal(socket.closed,true); agent.stop(); await tick();
});

test('structured stale partial result is retained and requires fresh read before write', async () => {
  const partial={status:'failed',results:[{status:'applied'}],failed:{index:1,code:'STALE',outcome:'rejected'},remainingFrom:2};
  let writes=0; const {agent}=setup({applyScenePatch:async()=>{writes++;return partial;}});const socket=register(agent);
  request(socket,1,'scene.read'); request(socket,2,'scene.patch',{basis:{},changes:[]});
  request(socket,3,'scene.patch',{basis:{},changes:[]}); await tick();
  assert.deepEqual(response(socket,2).result,partial); assert.equal(response(socket,3).error.code,-32006); assert.equal(writes,1);
  request(socket,4,'scene.read');request(socket,5,'scene.patch',{basis:{},changes:[]});await tick();assert.equal(writes,2);agent.stop();
});

test('a socket in closing state fences queued work before its close event', async () => {
  let finish, writes=0;
  const {agent}=setup({exportSceneJson:()=>new Promise(resolve=>{finish=resolve;}),applyScenePatch:async()=>{writes++;}});
  const socket=register(agent);request(socket,1,'scene.read');await tick();request(socket,2,'scene.patch',{basis:{},changes:[]});
  socket.readyState=2;finish({basis:{}});await tick();assert.equal(writes,0);assert.equal(response(socket,2),undefined);
  socket.close();agent.stop();
});

test('intent capabilities require the matching engine and complete facade', () => {
  const common={readSceneBasis:async()=>({}),readSceneIndex:async()=>({}),resources:{list:async()=>({})},createShape:async()=>({}),readSelection:async()=>({}),
    beginIntentGroup:async()=>({}),readIntentGroup:async()=>({}),finishIntentGroup:async()=>({}),previewIntentGroupTransform:async()=>({}),transformIntentGroup:async()=>({}),insertIntentGroupShapes:async()=>({})};
  for (const overrides of [{readBuildInfo:()=>({features:{}})},{readBuildInfo:()=>({features:{programmaticIntentGroup:1}}),finishIntentGroup:undefined}]) {
    const {agent}=setup({...common,...overrides});const socket=register(agent);
    assert(!socket.sent[0].params.capabilities.includes('document.intentBegin'));agent.stop();
  }
});

test('intent requests fence basis and authorization epoch and never replay a dispatched write', async () => {
  const basis={owner:'1'.repeat(32),documentId:'2'.repeat(32),target:{runtimeEpoch:'1',viewId:'1',viewEpoch:'1',attachmentEpoch:'1'},generation:'7'};
  let scopeEpoch='5',calls=0,finish;
  const status={closed:false,historyApplied:true,batches:[{batchId:'4'.repeat(32),commits:[{operationId:'5'.repeat(32),runtimeEpoch:'1',ordinal:'1',generation:'8'}]}]};
  const {agent}=setup({readBuildInfo:()=>({features:{programmaticIntentGroup:1}}),readSceneBasis:async()=>basis,readSceneIndex:async()=>({generation:'7',objects:[]}),
    resources:{list:async()=>({revision:'0',binding:'1',entries:[]})},createShape:async()=>({}),
    readSelection:async()=>({status:1,generation:'7',selectionRevision:'1',roots:[],count:0,primary:'0'.repeat(32),groupScope:null,scopeEpoch}),
    beginIntentGroup:async()=>({ok:true}),readIntentGroup:async()=>status,finishIntentGroup:async()=>({ok:true}),previewIntentGroupTransform:async()=>({ok:true,changed:false,preview:[]}),
    transformIntentGroup:async()=>{calls++;return new Promise(resolve=>finish=resolve);},insertIntentGroupShapes:async()=>({})});
  const socket=register(agent);assert(socket.sent[0].params.capabilities.includes('document.intentBegin'));
  const common={basis,groupId:'3'.repeat(32),scopeEpoch:'5'}, transform={objectIds:['6'.repeat(32)],matrix:[1,0,0,1,2,0]}, batchId='4'.repeat(32);
  request(socket,1,'document.intentBegin',common);await tick();assert.equal(response(socket,1).error.code,-32006);
  request(socket,2,'document.basis');await tick();request(socket,3,'document.intentBegin',{...common,scopeEpoch:'4'});await tick();
  assert.equal(response(socket,3).error.code,-32002);assert.equal(calls,0);
  request(socket,4,'document.basis');await tick();request(socket,5,'document.intentTransform',{...common,batchId,transform});await tick();assert.equal(calls,1);
  scopeEpoch='6';finish({ok:true,changed:true,commit:{operationId:'5'.repeat(32),runtimeEpoch:'1',ordinal:'1'}});await tick();
  assert.equal(response(socket,5).error.code,-32002);
  request(socket,6,'document.intentRead',common);await tick();assert.equal(response(socket,6).error.code,-32006);
  request(socket,7,'document.basis');await tick();request(socket,8,'document.intentRead',{...common,scopeEpoch:'6'});await tick();
  assert.deepEqual(response(socket,8).result,status);assert.equal(calls,1);
  status.batches.push(structuredClone(status.batches[0]));request(socket,9,'document.basis');await tick();
  request(socket,10,'document.intentRead',{...common,scopeEpoch:'6'});await tick();assert.equal(response(socket,10).error.code,-32004);
  assert.equal(calls,1);agent.stop();
});

test('fallback authorization scope survives reconnect and changes with agent activation', async () => {
  const {agent}=setup({readSelection:async()=>({status:1,generation:'1',selectionRevision:'1',roots:[],count:0,primary:'0'.repeat(32),groupScope:null})});
  const first=register(agent);request(first,1,'document.selection');await tick();const scope=response(first,1).result.scopeEpoch;assert.match(scope,/^(0|[1-9][0-9]*)$/);
  first.close();await new Promise(resolve=>setTimeout(resolve,10));const second=Socket.all.at(-1);second.open();second.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'new'}});
  request(second,2,'document.selection',{}, {sessionId:'s',canvasId:'c',connectionId:'new'});await tick();assert.equal(response(second,2).result.scopeEpoch,scope);
  agent.stop();agent.start({url:'ws://127.0.0.1:8765',token:'secret'});const third=Socket.all.at(-1);third.open();third.receive({jsonrpc:'2.0',id:'register',result:{connectionId:'conn'}});
  request(third,3,'document.selection');await tick();assert.notEqual(response(third,3).result.scopeEpoch,scope);agent.stop();
});
