import {test} from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {createHeadlessController} from '../../sdk/native/node/controller.mjs';
const sdk=process.env.AXIOM_W16_NATIVE_SDK;
test('installed native Controller groups batches with preview, recovery and one undo', {timeout:120000},async()=>{
 assert.ok(sdk&&path.isAbsolute(sdk),'set AXIOM_W16_NATIVE_SDK to the matching task build');
 const c=await createHeadlessController({library:path.join(sdk,'lib/axiom.framework/axiom'),options:{documentId:'a'.repeat(32),permission:'localSingleUser'}});
 try {
  assert.equal((await c.readBuildInfo()).features.programmaticIntentGroup,1);
  const ids=[];for(const x of [10,70,130])ids.push((await c.createShape({kind:'rectangle',bounds:{x,y:20,width:30,height:30}})).objectId);
  const groupId='1'.repeat(32),b1='2'.repeat(32),b2='3'.repeat(32);let basis=await c.readSceneBasis();
  await c.beginIntentGroup({basis,groupId});
  const preview=await c.previewIntentGroupTransform({basis,groupId,batchId:b1,objectIds:[ids[0]],matrix:[1,0,0,1,5,0]});
  assert.equal(preview.preview[0].matrix[4],15);assert(!('commit' in preview));assert.equal((await c.readSceneBasis()).generation,basis.generation);
  await c.transformIntentGroup({basis,groupId,batchId:b1,objectIds:[ids[0]],matrix:[1,0,0,1,5,0]});
  await c.transformObjects({generation:(await c.readState()).generation,objectIds:[ids[2]],matrix:[1,0,0,1,10,0]});
  await c.transformIntentGroup({basis:await c.readSceneBasis(),groupId,batchId:b2,objectIds:[ids[1]],matrix:[1,0,0,1,5,0]});
  const status=await c.readIntentGroup({basis:await c.readSceneBasis(),groupId});assert.deepEqual(status.batches.map(x=>x.batchId),[b1,b2]);
  basis=await c.readSceneBasis();await assert.rejects(c.transformIntentGroup({basis,groupId,batchId:b1,objectIds:[ids[0]],matrix:[1,0,0,1,5,0]}));
  assert.equal((await c.readSceneBasis()).generation,basis.generation);
  const positions=()=>Promise.all(ids.map(async id=>(await c.readShape(id)).transform[4]));
  await c.undo();assert.deepEqual(await positions(),[10,70,140]);await c.redo();assert.deepEqual(await positions(),[15,75,140]);
  await c.finishIntentGroup({basis:await c.readSceneBasis(),groupId});assert.equal((await c.readIntentGroup({basis:await c.readSceneBasis(),groupId})).closed,true);
 } finally {await c.close();}
});

test('restored native document previews, commits and undoes when Scene revisions differ', {timeout:120000},async()=>{
 assert.ok(sdk&&path.isAbsolute(sdk),'set AXIOM_W16_NATIVE_SDK to the matching task build');
 const {createHeadlessHost}=await import('../../sdk/native/node/controller.mjs');
 const {captureCheckpoint,restoreCheckpoint}=await import('../../sdk/native/node/checkpoint.mjs');
 const library=path.join(sdk,'lib/axiom.framework/axiom'),options={documentId:'b'.repeat(32),permission:'localSingleUser'};
 let first=await createHeadlessController({library,options}),host,restored;
 try {
  const shape=await first.createShape({kind:'rectangle',bounds:{x:20,y:20,width:30,height:30}});
  const checkpoint=await captureCheckpoint(first,options.documentId,'1');await first.close();first=undefined;
  host=await createHeadlessHost({library});restored=await restoreCheckpoint(host,checkpoint,options);
  const groupId='4'.repeat(32),batchId='5'.repeat(32),basis=await restored.readSceneBasis();
  await restored.beginIntentGroup({basis,groupId});const args={basis,groupId,batchId,objectIds:[shape.objectId],matrix:[1,0,0,1,5,0]};
  const preview=await restored.previewIntentGroupTransform(args);assert.equal(preview.preview[0].matrix[4],25);
  assert.equal((await restored.readSceneBasis()).generation,basis.generation);
  await restored.transformIntentGroup(args);assert.equal((await restored.readShape(shape.objectId)).transform[4],25);
  const image=await restored.exportImage({format:'png'});assert.deepEqual([...image.bytes.subarray(0,8)],[137,80,78,71,13,10,26,10]);
  await restored.undo();assert.equal((await restored.readShape(shape.objectId)).transform[4],20);
  await restored.redo();assert.equal((await restored.readShape(shape.objectId)).transform[4],25);
 } finally {if(first)await first.close();if(restored)await restored.close();if(host)await host.close();}
});
