import {readFile} from 'node:fs/promises';
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {validateSceneJson,exportSceneJson,applyScenePatch,importSceneJson,importSceneJsonAtomic,applyScenePatchAtomic} from '../../sdk/api/internal/scene-json.mjs';

const fixture = JSON.parse(await readFile(new URL('../../docs/planning/sdk/examples/scene-json-194-flow.json', import.meta.url)));
const modified = fn => {const scene = structuredClone(fixture); fn(scene); return scene;};
const rejects = (scene, code) => assert.throws(() => validateSceneJson(scene), e => e.code === code);
test('accepts the three-node flow and native round stroke', () => assert.equal(validateSceneJson(fixture), true));
test('rejects unknown versions, duplicate IDs and dangling references', () => {
  rejects(modified(s => s.version = 2), 'UNSUPPORTED_VERSION');
  rejects(modified(s => s.objects[1].id = s.objects[0].id), 'DUPLICATE_ID');
  rejects(modified(s => s.objects[6].start.objectId = 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'), 'DANGLING_REFERENCE');
  rejects(modified(s => s.objects[6].start.objectId = s.objects[3].id), 'DANGLING_REFERENCE');
});
test('rejects unknown fields, invalid values and unsupported objects', () => {
  rejects(modified(s => s.objects[0].newField = 1), 'INVALID_OBJECT');
  rejects(modified(s => s.objects[0].transform[0] = Infinity), 'INVALID_OBJECT');
  rejects(modified(s => s.objects[0].style.strokeWidth = 1e-300), 'INVALID_OBJECT');
  rejects(modified(s => s.objects[8].knots[0][2] = 65536), 'INVALID_OBJECT');
  rejects(modified(s => s.objects[8].seed = '18446744073709551616'), 'INVALID_OBJECT');
  rejects(modified(s => s.objects[6].start = {objectId:s.objects[0].id,hint:[.5,.5]}), 'INVALID_OBJECT');
  rejects(modified(s => s.objects[6].bend = 1), 'INVALID_OBJECT');
  rejects(modified(s => s.objects[0].kind = 'image'), 'INVALID_OBJECT');
});
test('export rejects stale reads and unsupported canonical objects', async () => {
  const shape=fixture.objects[0];
  const target={runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'};
  const source={readState:()=>({documentId:shape.id,target,generation:'1'}),readSceneIndex:()=>({generation:'1',objects:[{objectId:shape.id,kind:'shape'}]}),
    readShape:()=>({...shape,generation:'2'})};
  await assert.rejects(exportSceneJson(source,'test-owner'),e=>e.code==='STALE');
  source.readSceneIndex=()=>({generation:'1',objects:[{objectId:shape.id,kind:'image'}]});
  await assert.rejects(exportSceneJson(source,'test-owner'),e=>e.code==='UNSUPPORTED_OBJECT' && e.details.id===shape.id);
});
test('patch reports the committed prefix and rejected item', async () => {
  const before=fixture.objects[0],after=structuredClone(before),other=fixture.objects[1];after.style.opacity=.5;
  let generation='1';
  const basis={owner:'test-owner',documentId:before.id,target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation};
  const source={readState:()=>({...basis,generation}),readSceneIndex:()=>({generation,objects:[{objectId:before.id,kind:'shape'},{objectId:other.id,kind:'shape'}]}),
    readShape:id=>({...structuredClone(id===before.id?before:other),generation}),
    styleObjects:()=>{generation='2';return {changed:true,commit:{operationId:'1',runtimeEpoch:'1',ordinal:'1'}};},
    deleteObjects:()=>{throw Object.assign(new Error('BUSY'),{code:'BUSY'});}};
  const result=await applyScenePatch(source,'test-owner',[{action:'update',before,after},{action:'remove',before:other}],{basis});
  assert.equal(result.status,'failed');assert.equal(result.generation,'2');assert.equal(result.results.length,1);
  assert.deepEqual(result.failed,{index:1,id:other.id,code:'BUSY',outcome:'rejected'});assert.equal(result.remainingFrom,2);
});
test('incremental cancellation preserves the committed prefix and stops before the next write', async () => {
  const first=fixture.objects[0],second=fixture.objects[1];
  const controller=new AbortController();let generation='1',writes=0;
  const basis={owner:'test-owner',documentId:first.id,target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation};
  const source={readState:()=>({...basis,generation}),readSceneIndex:()=>({generation,objects:[]}),
    createShape:()=>{writes++;generation='2';controller.abort();return {commit:{operationId:first.id,runtimeEpoch:'1',ordinal:'1'}};}};
  const result=await applyScenePatch(source,'test-owner',[
    {action:'add',after:first},{action:'add',after:second}],{basis,signal:controller.signal});
  assert.equal(writes,1);assert.equal(result.status,'failed');assert.equal(result.generation,'2');
  assert.deepEqual(result.results.map(item=>item.id),[first.id]);
  assert.deepEqual(result.failed,{index:1,id:second.id,code:'CANCELLED',outcome:'rejected'});
  assert.equal(result.remainingFrom,2);
});
test('an already cancelled incremental import performs no write', async () => {
  const object=fixture.objects[0],controller=new AbortController();controller.abort();let writes=0;
  const basis={owner:'test-owner',documentId:object.id,target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'1'};
  const source={readState:()=>basis,readSceneIndex:()=>({generation:'1',objects:[]}),createShape:()=>{writes++;}};
  const result=await importSceneJson(source,'test-owner',{version:1,objects:[object]}, {basis,signal:controller.signal});
  assert.equal(writes,0);assert.equal(result.generation,'1');assert.deepEqual(result.results,[]);
  assert.deepEqual(result.failed,{index:0,id:object.id,code:'CANCELLED',outcome:'rejected'});
});
test('cancellation cannot turn a lost write result into a known rejection', async () => {
  const first=fixture.objects[0],second=fixture.objects[1];
  const controller=new AbortController();let writes=0;
  const basis={owner:'test-owner',documentId:first.id,target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'1'};
  const source={readState:()=>basis,readSceneIndex:()=>({generation:'1',objects:[]}),
    createShape:()=>{writes++;controller.abort();throw new Error('lost response');}};
  const result=await applyScenePatch(source,'test-owner',[
    {action:'add',after:first},{action:'add',after:second}],{basis,signal:controller.signal});
  assert.equal(writes,1);assert.equal(result.failed.index,0);assert.equal(result.failed.outcome,'unknown');
  assert.equal(result.results.length,0);
});
test('an adapter cancellation error after dispatch is an unknown write outcome', async () => {
  const object=fixture.objects[0];let writes=0;
  const basis={owner:'test-owner',documentId:object.id,target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'1'};
  const source={readState:()=>basis,readSceneIndex:()=>({generation:'1',objects:[]}),
    createShape:()=>{writes++;throw Object.assign(new Error('lost response'),{code:'CANCELLED'});}};
  const result=await importSceneJson(source,'test-owner',{version:1,objects:[object]},{basis});
  assert.equal(writes,1);assert.equal(result.failed.code,'CANCELLED');assert.equal(result.failed.outcome,'unknown');
});
test('a thrown null after one commit still reports the prefix and unknown item', async () => {
  const first=fixture.objects[0],second=fixture.objects[1];let generation='1',writes=0;
  const basis={owner:'test-owner',documentId:first.id,target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation};
  const source={readState:()=>({...basis,generation}),readSceneIndex:()=>({generation,objects:[]}),
    createShape:()=>{if(++writes===1){generation='2';return {commit:{operationId:first.id,runtimeEpoch:'1',ordinal:'1'}};}throw null;}};
  const result=await applyScenePatch(source,'test-owner',[
    {action:'add',after:first},{action:'add',after:second}],{basis});
  assert.equal(result.status,'failed');assert.equal(result.generation,'2');assert.equal(result.results.length,1);
  assert.deepEqual(result.failed,{index:1,id:second.id,code:'UNKNOWN',outcome:'unknown'});
});
test('a failing cancellation signal preserves earlier committed results', async () => {
  const first=fixture.objects[0],second=fixture.objects[1];let generation='1',writes=0;
  const basis={owner:'test-owner',documentId:first.id,target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation};
  const source={readState:()=>({...basis,generation}),readSceneIndex:()=>({generation,objects:[]}),
    createShape:()=>{writes++;generation='2';return {commit:{operationId:first.id,runtimeEpoch:'1',ordinal:'1'}};}};
  const signal={get aborted(){if(generation==='2')throw Error('signal unavailable');return false;}};
  const result=await applyScenePatch(source,'test-owner',[
    {action:'add',after:first},{action:'add',after:second}],{basis,signal});
  assert.equal(writes,1);assert.equal(result.results.length,1);assert.equal(result.generation,'2');
  assert.deepEqual(result.failed,{index:1,id:second.id,code:'INVALID_SIGNAL',outcome:'rejected'});
});
test('atomic shape import submits once, replays without a write, and rejects unsupported batches', async () => {
  const first=fixture.objects[0], second=fixture.objects[1];
  let generation='1', calls=0, commits=0;
  const saved=new Map();
  const basis=()=>({owner:'owner',documentId:first.id,target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation});
  const source={readBuildInfo:()=>({features:{scenePatchAtomic:1}}),readState:()=>basis(),
    readSceneIndex:()=>({generation,objects:[...saved.keys()].map(objectId=>({objectId,kind:'shape'}))}),
    readShape:id=>({...saved.get(id),generation})};
  const submit=({basis:expected,objects})=>{
    calls++; if(expected.generation!==generation) throw Object.assign(new Error(),{code:'STALE'});
    if(objects.length) {commits++;for(const o of objects)saved.set(o.id,structuredClone(o));generation=String(Number(generation)+1);}
    return {generation,changed:objects.length>0,commit:{operationId:first.id,runtimeEpoch:'1',ordinal:'1'}};
  };
  const result=await importSceneJsonAtomic(source,'owner',submit,{version:1,objects:[first,second]},{basis:basis()});
  assert.equal(result.status,'applied');assert.equal(result.generation,'2');assert.equal(calls,1);assert.equal(commits,1);
  const replay=await importSceneJsonAtomic(source,'owner',submit,{version:1,objects:[first,second]},{basis:basis()});
  assert.equal(replay.status,'noChange');assert.equal(commits,1);assert.equal(replay.results[0].status,'alreadyApplied');
  await assert.rejects(importSceneJsonAtomic(source,'owner',submit,{version:1,objects:[fixture.objects[6]]},{basis:basis()}));
  await assert.rejects(applyScenePatchAtomic(source,'owner',submit,[{action:'remove',before:first}],{basis:basis()}),e=>e.code==='UNSUPPORTED_ATOMIC');
  await assert.rejects(importSceneJsonAtomic(source,'owner',submit,{version:1,objects:[first]},{basis:{...basis(),generation:'1'}}),e=>e.code==='STALE');
  await assert.rejects(importSceneJsonAtomic(source,'owner',submit,{version:1,objects:Array(4097).fill(first)},{basis:basis()}),e=>e.code==='INVALID_SCENE');
  assert.equal(commits,1);
});
