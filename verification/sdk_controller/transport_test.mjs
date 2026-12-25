import assert from 'node:assert/strict';
import test from 'node:test';
const module=await import('../../sdk/api/internal/transport.mjs').catch(e=>{if(e.code==='ERR_MODULE_NOT_FOUND')return {};throw e;});

test('Programmatic stroke captures inputs before dispatch and rejects command injection',async()=>{
  const requests=[];let release;const barrier=new Promise(resolve=>release=resolve);
  const c=module.createTransportController({owner:'stroke',version:'test',
    async request(command,args){await barrier;requests.push({command,args});return {ok:true,objectId:'a',commit:{runtimeEpoch:'1',ordinal:'2',operationId:'b'}};},
    subscribe(){return()=>{};},async close(){}});
  const input={brush:{size:4,color:[0,0,1,1]},samples:[{x:10,y:20,tMs:0}]};
  const pending=c.submitStroke(input);input.samples[0].x=999;input.brush.color[2]=0;
  await assert.rejects(c.submitStroke({...input,command:'close'}),{code:'INVALID_ARGUMENT'});
  release();const result=await pending;
  assert.equal(result.commit.ordinal,'2');
  assert.equal(requests[0].command,'submitStroke');
  assert.equal(requests[0].args.samples[0].x,10);
  assert.equal(requests[0].args.brush.color[2],1);
  const erase={points:[[10,20],[30,40]],diameter:4};
  const erased=c.erasePath(erase);erase.points[0][0]=500;
  await erased;
  assert.deepEqual(requests[1],{command:'erasePath',args:{points:[[10,20],[30,40]],diameter:4}});
  await assert.rejects(c.erasePath({...erase,command:'close'}),{code:'INVALID_ARGUMENT'});
});

test('Programmatic object mutations capture inputs and reject extra command fields',async()=>{
  const requests=[];let release;const barrier=new Promise(resolve=>release=resolve);
  const c=module.createTransportController({owner:'object',version:'test',
    async request(command,args,bytes){await barrier;requests.push({command,args,bytes});return {ok:true,changed:true};},
    subscribe(){return()=>{};},async close(){}});
  const ids=['a','b'],patch={opacity:.5},target={objectId:'a',generation:'9'},bytes=new Uint8Array([1,2]);
  const styled=c.styleObjects({objectIds:ids,generation:'9',patch});
  const image=c.replaceImageById(bytes,'image/png',target);
  ids[0]='changed';patch.opacity=1;bytes[0]=9;target.generation='10';
  await assert.rejects(c.orderObjects({objectIds:[],generation:'9',placement:'front',command:'close'}),{code:'INVALID_ARGUMENT'});
  await assert.rejects(c.replaceImageById(bytes,'image/png',{...target,command:'close'}),{code:'INVALID_ARGUMENT'});
  release();await Promise.all([styled,image]);
  assert.deepEqual(requests[0].args,{objectIds:['a','b'],generation:'9',patch:{opacity:.5}});
  assert.deepEqual(requests[1].args,{objectId:'a',generation:'9',mime:'image/png'});
  assert.deepEqual(Array.from(requests[1].bytes),[1,2]);
});

test('Native controller delegates controls and history through the existing wire vocabulary',async()=>{
  assert.equal(typeof module.createTransportController,'function');
  const requests=[];
  const c=module.createTransportController({owner:'opaque-session',version:'0.3.0',
    async request(command,args={},bytes){requests.push({command,args,bytes});return {ok:true,value:command==='state'?{generation:'9007199254740993',selectionRevision:'18446744073709551615'}:null};},
    subscribe(){return ()=>{};},async close(){}});
  await c.selectBrush('watercolor-lite-v1',3);await c.selectTool('partialEraser');await c.undo();
  assert.deepEqual(requests.filter(r=>r.command==='control').map(r=>r.args),[
    {kind:'preset',profileId:'watercolor-lite-v1',revision:3},{kind:'tool',value:2},{kind:'eraser',mode:2},{kind:'undo'}]);
  assert.equal((await c.readState()).selectionRevision,'18446744073709551615');
  assert(!('request' in c));await assert.rejects(c.selectTool('foreign'),e=>e.code==='INVALID_ARGUMENT');
});

test('Foreign tokens are rejected before native dispatch, bytes copied before queue',async()=>{
  assert.equal(typeof module.createTransportController,'function');
  const requests=[];let resolve;const barrier=new Promise(r=>resolve=r);
  const c=module.createTransportController({owner:'A',version:'0.3.0',
    async request(command,args,bytes){await barrier;requests.push({command,args,bytes});return {ok:true};},subscribe(){return ()=>{};},async close(){}});
  await assert.rejects(c.resources.publish({owner:'B'},new Uint8Array([1])),e=>e.code==='WRONG_RUNTIME');
  assert.equal(requests.length,0);
  const bytes=new Uint8Array([9]);const pending=c.applyRemoteOperation(bytes);bytes[0]=3;resolve();await pending;
  assert.equal(requests[0].bytes[0],9);
});

test('Transport validates queued byte types and gates subscriptions after close',async()=>{
 const c=module.createTransportController({owner:'A',version:'0.3.0',async request(){return {ok:true};},subscribe(){return ()=>{};},async close(){}});
 await assert.rejects(c.applyRemoteOperation([1,2]),e=>e.code==='INVALID_ARGUMENT');
 await c.close();assert.throws(()=>c.subscribeState(()=>{}),e=>e.code==='CLOSED');
});

test('Native table commands capture generation and selection mutations carry both stamps',async()=>{
 const requests=[];
 const c=module.createTransportController({owner:'A',version:'0.3.0',async request(command,args){requests.push({command,args});return {ok:true,value:{generation:'9007199254740993',selectionRevision:'18446744073709551615'}};},subscribe(){return()=>{};},async close(){}});
 await c.table.create({rows:2,columns:2});await c.deleteSelection();
 const table=requests.find(r=>r.command==='table');assert.equal(table.args.generation,'9007199254740993');
 const control=requests.find(r=>r.command==='control');assert.equal(control.args.expectedGeneration,'9007199254740993');assert.equal(control.args.expectedSelectionRevision,'18446744073709551615');
});

test('Portable native controller works without structuredClone in Hermes',async()=>{
 const original=globalThis.structuredClone;globalThis.structuredClone=undefined;
 try{
  const requests=[];
  const c=module.createTransportController({owner:'A',version:'0.3.0',async request(command,args,bytes){requests.push({command,args,bytes});return {ok:true,value:{generation:'1'}};},subscribe(){return()=>{};},async close(){}});
  const input=new Uint8Array([8,4]);const pending=c.applyRemoteOperation(input);input[0]=99;await pending;
  assert.equal(requests[0].bytes[0],8);await c.close();
 }finally{globalThis.structuredClone=original;}
});

test('Atomic scene calls through the portable RN transport copy inputs and fence the owner',async()=>{
 const original=globalThis.structuredClone;globalThis.structuredClone=undefined;
 let release;const gate=new Promise(r=>release=r);const requests=[];
 const target={runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'};
 const documentId='10000000000000000000000000000000';
 const basis={owner:'A',documentId,target:{...target},generation:'1'};
 const object={id:'20000000000000000000000000000000',kind:'shape',shape:'rectangle',transform:[1,0,0,1,5,6],width:10,height:12,
   style:{fill:[1,1,1,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:1,opacity:1}};
 const c=module.createTransportController({owner:'A',version:'test',async request(command,args){
   requests.push({command,args});
   if(command==='version'){await gate;return {ok:true,features:{scenePatchAtomic:1}};}
   if(command==='state')return {ok:true,value:{documentId,target,generation:'1'}};
   if(command==='readSceneIndex')return {ok:true,value:{generation:'1',objects:[]}};
   if(command==='insertSceneShapesAtomic')return {ok:true,changed:true,generation:'2',commit:{operationId:object.id,runtimeEpoch:'1',ordinal:'1'}};
   throw Error('unexpected command');
 },subscribe(){return()=>{};},async close(){}});
 try {
   const pending=c.importSceneJsonAtomic({version:1,objects:[object]},{basis});
   object.transform[4]=999;basis.target.viewEpoch='99';release();
   const result=await pending;
   assert.equal(result.status,'applied');assert.equal(result.generation,'2');
   const writes=requests.filter(r=>r.command==='insertSceneShapesAtomic');
   assert.equal(writes.length,1);assert.equal(writes[0].args.objects[0].transform[4],5);
   assert.equal(writes[0].args.basis.target.viewEpoch,'3');
   await assert.rejects(c.applyScenePatchAtomic([],{basis:{...basis,owner:'foreign'}}),e=>e.code==='WRONG_RUNTIME');
   assert.equal(requests.filter(r=>r.command==='insertSceneShapesAtomic').length,1);
 } finally {globalThis.structuredClone=original;await c.close();}
});

test('Atomic RN transport never falls back if native capability is missing',async()=>{
 const calls=[];
 const c=module.createTransportController({owner:'A',version:'test',async request(command){
   calls.push(command);return {ok:true,features:{}};
 },subscribe(){return()=>{};},async close(){}});
 await assert.rejects(c.importSceneJsonAtomic({version:1,objects:[]},{basis:{owner:'A'}}),e=>e.code==='UNSUPPORTED_ATOMIC');
 assert.deepEqual(calls,['version']);await c.close();
});

test('Portable controller advertises cooperative cancellation and cancels before native dispatch',async()=>{
 const calls=[],target={runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'};
 const documentId='10000000000000000000000000000000',id='20000000000000000000000000000000';
 const basis={owner:'A',documentId,target,generation:'1'};
 const object={id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,5,6],width:10,height:12,
   style:{fill:[1,1,1,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:1,opacity:1}};
 const c=module.createTransportController({owner:'A',version:'test',async request(command){
   calls.push(command);
   if(command==='version')return {ok:true,features:{scenePatchAtomic:1}};
   if(command==='state')return {ok:true,value:{documentId,target,generation:'1'}};
   if(command==='readSceneIndex')return {ok:true,value:{generation:'1',objects:[]}};
   throw Error('unexpected native write');
 },subscribe(){return()=>{};},async close(){}});
 const info=await c.readBuildInfo();assert.equal(info.features.sceneIncrementalCancellation,1);
 const signal=new AbortController();signal.abort();
 const result=await c.importSceneJson({version:1,objects:[object]},{basis,signal:signal.signal});
 assert.equal(result.failed.code,'CANCELLED');assert.equal(result.failed.outcome,'rejected');
 assert.equal(calls.includes('createShape'),false);await c.close();
});

test('Portable incremental Scene submission captures values while borrowing the signal',async()=>{
 let release;const gate=new Promise(r=>release=r),calls=[];
 const target={runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'};
 const documentId='10000000000000000000000000000000',id='20000000000000000000000000000000';
 let generation='1',first=true;
 const basis={owner:'A',documentId,target:{...target},generation};
 const object={id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,5,6],width:10,height:12,
   style:{fill:[1,1,1,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:1,opacity:1}};
 const c=module.createTransportController({owner:'A',version:'test',async request(command,args){
   calls.push({command,args});
   if(command==='state'){if(first){first=false;await gate;}return {ok:true,value:{documentId,target,generation}};}
   if(command==='readSceneIndex')return {ok:true,value:{generation,objects:[]}};
   if(command==='createShape'){generation='2';return {ok:true,commit:{operationId:id,runtimeEpoch:'1',ordinal:'1'}};}
   throw Error('unexpected command');
 },subscribe(){return()=>{};},async close(){}});
 const controller=new AbortController();
 const pending=c.importSceneJson({version:1,objects:[object]},{basis,signal:controller.signal});
 object.transform[4]=999;basis.target.viewEpoch='99';release();
 const result=await pending;
 assert.equal(result.status,'applied');assert.equal(calls.find(x=>x.command==='createShape').args.bounds.x,5);
 await c.close();
});

test('Intent group transport fences SDK owner and delegates value requests',async()=>{
 const calls=[],groupId='10000000000000000000000000000001',batchId='10000000000000000000000000000002';
 const basis={owner:'A',documentId:'10000000000000000000000000000003',target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'5'};
 const c=module.createTransportController({owner:'A',version:'test',async request(command,args){
   calls.push({command,args});
   if(command==='version')return {ok:true,features:{programmaticIntentGroup:1}};
   if(command==='readIntentGroup')return {ok:true,bytes:new Uint8Array(),value:{closed:false,historyApplied:true,batches:[]}};
   if(command==='previewGroupTransformObjects')return {ok:true,bytes:new Uint8Array(),changed:true,preview:[]};
   if(command==='beginIntentGroup'||command==='finishIntentGroup')return {ok:true,bytes:new Uint8Array()};
   return {ok:true,bytes:new Uint8Array(),changed:true};
 },subscribe(){return()=>{};},async close(){}});
 await assert.rejects(c.beginIntentGroup({groupId,basis:{...basis,owner:'foreign'}}),e=>e.code==='WRONG_RUNTIME');
 assert.equal(calls.length,0);
 assert.deepEqual(await c.beginIntentGroup({groupId,basis}),{ok:true});
 assert.deepEqual(await c.previewIntentGroupTransform({groupId,batchId,basis,objectIds:[groupId],matrix:[1,0,0,1,2,0]}),{ok:true,changed:true,preview:[]});
 await c.transformIntentGroup({groupId,batchId,basis,objectIds:[groupId],matrix:[1,0,0,1,2,0]});
 assert.equal((await c.readIntentGroup({groupId,basis})).historyApplied,true);
 const object={id:'10000000000000000000000000000004',kind:'shape',shape:'rectangle',transform:[1,0,0,1,5,6],width:10,height:12,
   style:{fill:[1,1,1,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:1,opacity:1}};
 await c.insertIntentGroupShapes({groupId,batchId,basis,objects:[object]});
 const beforeUnsupported=calls.length;
 await assert.rejects(c.insertIntentGroupShapes({groupId,batchId,basis,objects:[{...object,transform:[2,0,0,1,5,6]}]}),e=>e.code==='UNSUPPORTED_ATOMIC');
 assert.equal(calls.length,beforeUnsupported);
 const begin=calls.find(x=>x.command==='beginIntentGroup');
 assert.deepEqual(begin.args.basis,{documentId:basis.documentId,target:basis.target,generation:basis.generation});
 await c.finishIntentGroup({groupId,basis});await c.close();
});

test('Native reads reject while close is waiting for its owner',async()=>{
 let release;const barrier=new Promise(r=>release=r);
 const c=module.createTransportController({owner:'A',version:'0.3.0',async request(){return {ok:true,value:{}};},subscribe(){return()=>{};},close:()=>barrier});
 const closing=c.close();await Promise.resolve();
 await assert.rejects(c.readState(),e=>e.code==='BUSY');release();await closing;
});

test('Clipboard controller returns owned bytes and complete owner-bound stamps',async()=>{
 const stamp=['18446744073709551615','9007199254740993','13','17','19','23','29','31'];
 const bytes=new Uint8Array([65,88,67,66]);const requests=[];
 const c=module.createTransportController({owner:'A',version:'test',async request(command,args){requests.push({command,args});return {ok:true,value:{version:1,stamp,roots:[[1,2,3,4]],objectCount:1},bytes};},subscribe(){return()=>{};},async close(){}});
 assert.equal(typeof c.copySelection,'function');
 for(const name of ['cutSelection','duplicateSelection','pasteObjects'])assert.equal(typeof c[name],'function');
 const result=await c.copySelection();assert.deepEqual(result.stamp,{owner:'A',token:stamp});assert.deepEqual(result.bytes,bytes);
 bytes[0]=0;stamp[3]='99';assert.equal(result.bytes[0],65);assert.equal(result.stamp.token[3],'17');
 assert.deepEqual(requests,[{command:'clipboard',args:{action:'copy'}}]);
 await assert.rejects(c.cutSelection({owner:'B',token:result.stamp.token}),e=>e.code==='WRONG_RUNTIME');assert.equal(requests.length,1);
});

test('Clipboard mutations retain captured inputs while queued and propagate stale receipts',async()=>{
 const stamp=['18446744073709551615','13','17','19','9007199254740993','29','31','37'];
 const requests=[];let release;const barrier=new Promise(r=>release=r);
 const c=module.createTransportController({owner:'A',version:'test',async request(command,args,bytes){
  if(command==='remote')await barrier;
  if(command==='multi')return {ok:true,value:{stamp}};
  requests.push({command,args,bytes});
  if(args.action==='cut')return {ok:false,code:'STALE_CLIPBOARD'};
  return {ok:true,changed:true};
 },subscribe(){return()=>{};},async close(){}});
 assert.equal(typeof c.pasteObjects,'function');const hold=c.applyRemoteOperation(new Uint8Array([1]));
 const bytes=new Uint8Array([65,88,67,66]);const offset=[24,32];const paste=c.pasteObjects(bytes,{offset});const duplicate=c.duplicateSelection();
 bytes[0]=0;offset[0]=99;await new Promise(r=>setImmediate(r));stamp[4]='999';release();await Promise.all([hold,paste,duplicate]);
 const mutations=requests.filter(r=>r.command==='clipboard');assert.deepEqual(mutations.map(r=>r.args.action),['paste','duplicate']);
 assert.equal(mutations[0].bytes[0],65);assert.deepEqual(mutations[0].args.offset,[24,32]);assert.equal(mutations[0].args.stamp[4],'9007199254740993');assert.deepEqual(mutations[1].args.stamp,mutations[0].args.stamp);
 await assert.rejects(c.cutSelection({owner:'A',token:stamp}),e=>e.code==='STALE_CLIPBOARD');
});

test('Clipboard rejects malformed options and oversized bytes without native dispatch',async()=>{
 let requests=0;const c=module.createTransportController({owner:'A',version:'test',async request(){++requests;return {ok:true};},subscribe(){return()=>{};},async close(){}});
 assert.equal(typeof c.pasteObjects,'function');
 for(const bytes of [[1,2],new Uint8Array(16777217)])await assert.rejects(c.pasteObjects(bytes),e=>e.code==='INVALID_ARGUMENT');
 for(const options of [{offset:[1]}, {offset:[1,Infinity]}, {internal:true},null]){
  await assert.rejects(c.duplicateSelection(options),e=>e.code==='INVALID_ARGUMENT');
  await assert.rejects(c.pasteObjects(new Uint8Array([1]),options),e=>e.code==='INVALID_ARGUMENT');
 }
 assert.equal(requests,0);
});
test('Controller reads the effective cache configuration via public diagnostics', async () => {
  const requests = [];
  const state = {
    profile: 'unlimited', supportedProfiles: ['low', 'medium', 'high', 'higher', 'extreme', 'maximum', 'ultra', 'unlimited'],
    limits: {optionalBytes: null, sharedBytes: null, entryBytes: null},
  };
  const c = module.createTransportController({
    owner: 'opaque-session', version: 'test',
    async request(command, args) { requests.push({command, args}); return {ok: true, value: state}; },
    subscribe() { return () => {}; }, async close() {},
  });
  assert.deepEqual(await c.diagnostics.readCacheProfile(), state);
  assert.deepEqual(requests, [{command: 'diagnostics', args: {action: 'readCacheProfile'}}]);
  await c.close();
  await assert.rejects(c.diagnostics.readCacheProfile(), {code: 'CLOSED'});
});
test('Controller preserves exact cache usage byte counts', async () => {
  const usage = {canonicalBytes: '9007199254740993', previewBytes: '0'};
  const c = module.createTransportController({
    owner: 'opaque-session', version: 'test',
    async request(command, args) {
      assert.equal(command, 'diagnostics');
      assert.deepEqual(args, {action: 'readCacheUsage'});
      return {ok: true, value: usage};
    },
    subscribe() { return () => {}; }, async close() {},
  });
  assert.deepEqual(await c.diagnostics.readCacheUsage(), usage);
  await c.close();
  await assert.rejects(c.diagnostics.readCacheUsage(), {code: 'CLOSED'});
});

test('Skia hold uses shared diagnostics and rejects invalid times before native dispatch', async () => {
  const requests = [];
  const c = module.createTransportController({
    owner: 'timing', version: '2.3.0.0',
    async request(command, args) {
      requests.push({command, args});
      return {ok: true, value: args.ms ?? 250};
    },
    subscribe() { return () => {}; }, async close() {},
  });
  assert.equal(await c.diagnostics.readInkPreviewHoldMs(), 250);
  for (const ms of [0, 623, 1000]) assert.equal(await c.diagnostics.setInkPreviewHoldMs(ms), ms);
  for (const ms of [-1, 1001, 10.5, NaN, '500', null])
    await assert.rejects(c.diagnostics.setInkPreviewHoldMs(ms), {code: 'INVALID_ARGUMENT'});
  assert.deepEqual(requests, [
    {command: 'diagnostics', args: {action: 'readInkPreviewHoldMs'}},
    ...[0, 623, 1000].map(ms => ({command: 'diagnostics', args: {action: 'setInkPreviewHoldMs', ms}})),
  ]);
  await c.close();
  await assert.rejects(c.diagnostics.readInkPreviewHoldMs(), {code: 'CLOSED'});
});
