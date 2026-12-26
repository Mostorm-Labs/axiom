import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {readFile} from 'node:fs/promises';
import {withBrowser} from '../mcp-p0-e2e/browser-harness.mjs';
const sdk=process.env.AXIOM_W16_WEB_SDK;
const html=`<!doctype html><div id="board" style="width:600px;height:400px"></div><script type="module">
import {createController} from '/sdk/axiom.mjs';
try {
 const c=await createController({mount:document.getElementById('board'),documentId:'19300000000000000000000000000061',permission:'localSingleUser'});
 const groupId='19400000000000000000000000000061',batch1='19400000000000000000000000000062',batch2='19400000000000000000000000000063';
 const code=async f=>{try{await f();return 'SUCCESS';}catch(e){return e.code||String(e);}};
 window.p0={async run(){
  const ids=[];for(const x of [10,70,130])ids.push((await c.createShape({kind:'rectangle',bounds:{x,y:20,width:30,height:30}})).objectId);
  const initial=await c.readSceneBasis();await c.beginIntentGroup({groupId,basis:initial});
  const preview=await c.previewIntentGroupTransform({groupId,batchId:batch1,basis:initial,objectIds:[ids[0]],matrix:[1,0,0,1,5,0]});
  const afterPreview=await c.readSceneBasis();const previewX=(await c.readShape(ids[0])).transform[4];
  const stale=await code(()=>c.transformIntentGroup({groupId,batchId:batch1,basis:{...initial,owner:'foreign'},objectIds:[ids[0]],matrix:[1,0,0,1,5,0]}));
  await c.transformIntentGroup({groupId,batchId:batch1,basis:initial,objectIds:[ids[0]],matrix:[1,0,0,1,5,0]});
  let state=await c.readState();await c.transformObjects({objectIds:[ids[2]],matrix:[1,0,0,1,10,0],generation:state.generation});
  await c.transformIntentGroup({groupId,batchId:batch2,basis:await c.readSceneBasis(),objectIds:[ids[1]],matrix:[1,0,0,1,5,0]});
  const shape={id:'19400000000000000000000000000065',kind:'shape',shape:'rectangle',transform:[1,0,0,1,190,20],width:30,height:30,style:{fill:[1,1,1,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:1,opacity:1}};
  await c.insertIntentGroupShapes({groupId,batchId:'19400000000000000000000000000066',basis:await c.readSceneBasis(),objects:[shape]});
  const status=await c.readIntentGroup({groupId,basis:await c.readSceneBasis()});
  const prior=(await c.readState()).generation;
  const duplicate=await code(async()=>c.transformIntentGroup({groupId,batchId:batch1,basis:await c.readSceneBasis(),objectIds:[ids[0]],matrix:[1,0,0,1,5,0]}));
  const afterDuplicate=(await c.readState()).generation;
  const coords=async()=>Promise.all(ids.map(async id=>(await c.readShape(id)).transform[4]));
  await c.undo();const undo=await coords(),undoCount=(await c.readState()).objects;await c.redo();const redo=await coords(),redoCount=(await c.readState()).objects;
  await c.finishIntentGroup({groupId,basis:await c.readSceneBasis()});
  const closed=await c.readIntentGroup({groupId,basis:await c.readSceneBasis()});
  const rejected=await code(async()=>c.transformIntentGroup({groupId,batchId:'19400000000000000000000000000064',basis:await c.readSceneBasis(),objectIds:[ids[0]],matrix:[1,0,0,1,5,0]}));
  const info=await c.readBuildInfo();await c.close();return {info,status,preview,initial,afterPreview,previewX,stale,duplicate,prior,afterDuplicate,undo,redo,undoCount,redoCount,closed,rejected};
 }};
}catch(e){window.p0error=String(e?.stack||e);}
</script>`;
test('real Web Runtime recovers and undoes grouped transforms without touching an interleaved edit',{timeout:120000},async()=>{
 assert.ok(sdk,'set AXIOM_W16_WEB_SDK to the matching task build');
 const wasm=createHash('sha256').update(await readFile(sdk+'/axiom.wasm')).digest('hex');
 await withBrowser({sdk,html},async({evaluate,browserVersion})=>{
  const r=await evaluate('window.p0.run()');assert.equal(r.info.features.programmaticIntentGroup,1);
  assert.equal(r.preview.preview[0].matrix[4],15);assert.equal(r.previewX,10);assert.equal(r.afterPreview.generation,r.initial.generation);
  assert.equal(r.stale,'WRONG_RUNTIME');assert.equal(r.status.batches.length,3);
  assert.equal(r.status.batches[0].batchId,'19400000000000000000000000000062');
  assert.equal(r.status.batches[1].batchId,'19400000000000000000000000000063');
  assert.equal(r.duplicate,'REJECTED');assert.equal(r.prior,r.afterDuplicate);
  assert.deepEqual(r.undo,[10,70,140]);assert.deepEqual(r.redo,[15,75,140]);assert.equal(r.undoCount,3);assert.equal(r.redoCount,4);
  assert.equal(r.closed.closed,true);assert.equal(r.rejected,'REJECTED');
  console.log(JSON.stringify({browserVersion,wasm,build:r.info,status:r.status}));
 });
});
