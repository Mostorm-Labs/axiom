import {readFile} from 'node:fs/promises';
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {validateSceneJson, exportSceneJson, applyScenePatch} from '../../sdk/api/internal/scene-json.mjs';

const scene = JSON.parse(await readFile(new URL('../../skills/axiom-scene/assets/login.axiom.json', import.meta.url)));
const clone = structuredClone;
const shapeIds = scene.objects.filter(o => o.kind === 'shape').map(o => o.id);
const labelIds = scene.objects.filter(o => o.kind === 'text').map(o => o.id);
const owner = 'login-test';

function simulatedRuntime() {
  let generation = 1;
  const objects = clone(scene.objects);
  const target = {runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'};
  const read = id => ({...clone(objects.find(o => o.id === id)), generation:String(generation)});
  return {
    readState: () => ({documentId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',target,generation:String(generation)}),
    readSceneIndex: () => ({generation:String(generation),objects:objects.map(o=>({objectId:o.id,kind:o.kind}))}),
    readShape: read, readPlainText: read, readSimpleConnector: read,
    updateTextObject: ({objectId,content}) => {
      objects.find(o=>o.id===objectId).content=content; generation++;
      return {changed:true,commit:{operationId:'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',runtimeEpoch:'1',ordinal:String(generation)}};
    },
    userMove: (id,x,y) => {objects.find(o=>o.id===id).transform=[1,0,0,1,x,y]; generation++;},
  };
}

test('natural language login example is a valid connected three-node scene', () => {
  assert.equal(validateSceneJson(scene),true);
  assert.deepEqual(scene.objects.filter(o=>o.kind==='text').map(o=>o.content),['Enter credentials','Verify identity','Login successful']);
  assert.equal(shapeIds.length,3); assert.equal(new Set(scene.objects.map(o=>o.id)).size,8);
  const links=scene.objects.filter(o=>o.kind==='connector');
  assert.deepEqual(links.map(o=>[o.start.objectId,o.end.objectId]),[[shapeIds[0],shapeIds[1]],[shapeIds[1],shapeIds[2]]]);
  const invalid=clone(scene); invalid.objects[6].end.objectId=labelIds[0];
  assert.throws(()=>validateSceneJson(invalid),e=>e.code==='DANGLING_REFERENCE');
});

test('targeted update preserves a different user-moved shape and detects stale or conflicting edits', async () => {
  const runtime=simulatedRuntime();
  const initial=await exportSceneJson(runtime,owner);
  runtime.userMove(shapeIds[0],75,155);
  const afterMove=await exportSceneJson(runtime,owner);
  const before=afterMove.scene.objects.find(o=>o.id===labelIds[1]);
  const after={...clone(before),content:'Identity verified'};
  await assert.rejects(applyScenePatch(runtime,owner,[{action:'update',before,after}],{basis:initial.basis}),e=>e.code==='STALE');
  const result=await applyScenePatch(runtime,owner,[{action:'update',before,after}],{basis:afterMove.basis});
  assert.equal(result.status,'applied'); assert.equal(result.results.length,1);
  const final=await exportSceneJson(runtime,owner);
  assert.deepEqual(final.scene.objects.filter(o=>o.id!==before.id),afterMove.scene.objects.filter(o=>o.id!==before.id));
  assert.equal(final.scene.objects.find(o=>o.id===before.id).content,'Identity verified');
  assert.deepEqual(final.scene.objects.find(o=>o.id===shapeIds[0]).transform,[1,0,0,1,75,155]);
  const conflicting={...clone(before),content:'Another change'};
  await assert.rejects(applyScenePatch(runtime,owner,[{action:'update',before,after:conflicting}],{basis:final.basis}),e=>e.code==='CONFLICT');
  const retry=await applyScenePatch(runtime,owner,[{action:'update',before,after}],{basis:final.basis});
  assert.equal(retry.results[0].status,'alreadyApplied');
});
