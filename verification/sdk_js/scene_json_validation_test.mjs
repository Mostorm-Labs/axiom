import {readFile} from 'node:fs/promises';
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {validateSceneJson,exportSceneJson,applyScenePatch} from '../../sdk/api/internal/scene-json.mjs';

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
