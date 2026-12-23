import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {readFile} from 'node:fs/promises';
import {withBrowser} from '../mcp-p0-e2e/browser-harness.mjs';
const sdk=process.env.AXIOM_W1_WEB_SDK;
const shared=JSON.parse(await readFile(new URL('../../tools/axiom-cli/examples/scene.json',import.meta.url))).objects[0];
const html=`<!doctype html><div id="a" style="width:600px;height:400px"></div><div id="b" style="width:600px;height:400px"></div><script type="module">
import {createController,createWebCommandClient} from '/sdk/axiom.mjs';
try {
 const a=await createController({mount:document.getElementById('a'),documentId:'11111111111111111111111111111111',permission:'localSingleUser'});
 const b=await createController({mount:document.getElementById('b'),documentId:'22222222222222222222222222222222',permission:'localSingleUser'});
 const commands=createWebCommandClient();let granted=true, lose=false, writes=0;
 const wrapped={readBuildInfo:()=>a.readBuildInfo(),exportSceneJson:()=>a.exportSceneJson(),exportImage:x=>a.exportImage(x),importSceneJson:(...x)=>a.importSceneJson(...x),applyScenePatchAtomic:(...x)=>a.applyScenePatchAtomic(...x),async applyScenePatch(...x){writes++;const r=await a.applyScenePatch(...x);if(lose){lose=false;throw Error('injected lost response');}return r;}};
 const x={sessionId:'one',canvasId:'same',connectionId:'a'}, y={sessionId:'two',canvasId:'same',connectionId:'b'};
 const revoke=commands.register({target:x,controller:wrapped,authorize:()=>granted});
 commands.register({target:y,controller:b,authorize:()=>true});
 const shape=(id,offset)=>({id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,offset,30],width:100,height:70,style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}});
 const read=t=>commands.execute({command:'live_read',target:t});
 const code=async f=>{try{await f();return 'SUCCESS';}catch(e){return e.code||String(e);}};
 window.p0={async run(){
  const initial=await read(x), other=await read(y);
  const added=await commands.batch({target:x,basis:initial.basis,changes:[{action:'add',after:${JSON.stringify(shared)}},{action:'add',after:shape('10000000000000000000000000000002',150)}]});
  const otherAdd=await commands.execute({command:"live_import",target:y,basis:other.basis,scene:{version:1,objects:[{...${JSON.stringify(shared)},transform:[1,0,0,1,400,30]}]}});
  let otherRead=await read(y);const atomic=await commands.batch({target:y,basis:otherRead.basis,atomic:true,changes:[{action:"add",after:shape("10000000000000000000000000000005",500)}]});
  await b.undo();otherRead=await read(y);const isolation={count:otherRead.scene.objects.length,x:otherRead.scene.objects[0].transform[4],status:otherAdd.status,atomic:atomic.status};
  let scene=await read(x);
  const same=await commands.batch({target:x,basis:scene.basis,changes:[{action:"add",after:scene.scene.objects[0]}]});
  scene=await read(x);const conflictBefore={...scene.scene.objects[0],width:scene.scene.objects[0].width+1};const directConflict=await code(()=>a.applyScenePatch([{action:"remove",before:conflictBefore}],{basis:scene.basis}));const conflict=await code(()=>commands.batch({target:x,basis:scene.basis,changes:[{action:"remove",before:{...scene.scene.objects[0],width:scene.scene.objects[0].width+1}}]}));
  scene=await read(x);
  const image=await commands.execute({command:'live_screenshot',target:x});
  const bitmap=await createImageBitmap(new Blob([image.bytes],{type:image.mimeType}));const canvas=document.createElement("canvas");canvas.width=bitmap.width;canvas.height=bitmap.height;const context=canvas.getContext("2d");context.drawImage(bitmap,0,0);const pixels=context.getImageData(0,0,bitmap.width,bitmap.height).data;let colored=0;for(let i=0;i<pixels.length;i+=4)if(pixels[i+3] && pixels[i]!==pixels[i+1])colored++;
  const cap=await commands.capabilities(x);
  const absentClient=createWebCommandClient();absentClient.register({target:y,controller:{exportSceneJson:()=>b.exportSceneJson()},authorize:()=>true});
  const absent=await code(()=>absentClient.batch({target:y,basis:other.basis,changes:[],atomic:true}));
  const before=scene.scene.objects[0], moved={...before,transform:[1,0,0,1,before.transform[4]+5,before.transform[5]]};
  await a.applyScenePatch([{action:'update',before,after:moved}],{basis:scene.basis});
  const directStale=await code(()=>a.applyScenePatch([{action:"remove",before}],{basis:scene.basis}));const stale=await code(()=>commands.batch({target:x,basis:scene.basis,changes:[{action:'remove',before}]}));
  scene=await read(x);
  const partial=await commands.batch({target:x,basis:scene.basis,changes:[{action:'add',after:shape('10000000000000000000000000000003',270)},{action:'add',after:{id:'10000000000000000000000000000004',kind:'text',transform:[1,0,0,1,20,180],content:'text',width:100,fontId:'99999999999999999999999999999999'}}]});
  scene=await read(x);const actual=scene.scene.objects.find(o=>o.id==='11111111111111111111111111111111');
  lose=true;const lost=await code(()=>commands.batch({target:x,basis:scene.basis,changes:[{action:'update',before:actual,after:{...actual,transform:[1,0,0,1,actual.transform[4]+7,actual.transform[5]]}}]}));
  const beforeRetry=writes;const retry=await code(()=>commands.batch({target:x,basis:scene.basis,changes:[]}));const afterRetry=writes;
  const afterLost=await read(x);granted=false;const denied=await code(()=>read(x));granted=true;revoke();const revoked=await code(()=>read(x));
  const undo=await a.undo();const afterUndo=await a.exportSceneJson();
  return {build:await a.readBuildInfo(),same,conflict,directConflict,directStale,initial:initial.scene.objects.length,isolation,added,sceneCount:scene.scene.objects.length,image:{width:bitmap.width,height:bitmap.height,mimeType:image.mimeType,bytes:image.bytes.length,colored},cap,absent,stale,partial,lost,retry,beforeRetry,afterRetry,lostX:afterLost.scene.objects.find(o=>o.id===actual.id).transform[4],originalX:actual.transform[4],denied,revoked,undo,undoX:afterUndo.scene.objects.find(o=>o.id===actual.id).transform[4]};
 }};
}catch(e){window.p0error=String(e?.stack||e);}
</script>`;
test('public command API against browser and built WASM', {skip:!sdk&&'set AXIOM_W1_WEB_SDK',timeout:120000},async()=>{
  const wasm=createHash('sha256').update(await readFile(sdk+'/axiom.wasm')).digest('hex');
  await withBrowser({sdk,html},async({evaluate,browserVersion})=>{
    const r=await evaluate('window.p0.run()');
    assert.equal(r.initial,0);assert.equal(r.isolation.count,1);assert.equal(r.isolation.x,400);assert.equal(r.isolation.status,"applied");assert.equal(r.isolation.atomic,"applied");assert.equal(r.added.status,'applied');assert.equal(r.added.results.length,2);
    assert.equal(r.directConflict,"CONFLICT");assert.equal(r.directStale,"STALE");assert.equal(r.same.results[0].status,"alreadyApplied");assert.equal(r.conflict,"LIVE_WRITE_OUTCOME_UNKNOWN");
    assert.equal(r.image.mimeType,'image/png');assert.ok(r.image.width>0&&r.image.height>0&&r.image.bytes>0&&r.image.colored>0);
    assert.ok(r.cap.methods.includes('scene.patch'));assert.equal(r.absent,'LIVE_CAPABILITY_UNSUPPORTED');assert.equal(r.stale,'LIVE_WRITE_OUTCOME_UNKNOWN');
    assert.equal(r.partial.status,'failed',JSON.stringify(r.partial));assert.equal(r.partial.results.length,1);assert.equal(r.partial.results[0].status,'applied');
    assert.equal(r.lost,'LIVE_WRITE_OUTCOME_UNKNOWN');assert.equal(r.retry,'LIVE_READ_REQUIRED_NOT_DISPATCHED');assert.equal(r.beforeRetry,r.afterRetry);
    assert.equal(r.lostX,r.originalX+7);assert.equal(r.undoX,r.originalX);assert.equal(r.denied,'LIVE_ACCESS_DENIED');assert.equal(r.revoked,'LIVE_TARGET_UNAVAILABLE');
    console.log(JSON.stringify({browserVersion,wasm,build:r.build,partial:r.partial,image:r.image}));
  });
});
