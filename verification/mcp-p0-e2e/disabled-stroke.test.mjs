import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {readFile} from 'node:fs/promises';
import path from 'node:path';
import {withBrowser} from './browser-harness.mjs';

const sdk=process.env.AXIOM_P0_WEB_SDK;
const html=`<!doctype html><meta charset="utf-8"><div id="a" style="width:300px;height:300px"></div><div id="b" style="width:300px;height:300px"></div><script type="module">
import {createRuntime} from '/sdk/axiom.mjs';
try {
 const make=(id,documentId,restore)=>createRuntime({mount:document.getElementById(id),documentId,permission:'localSingleUser',restore});
 const documentId='19700000000000000000000000000001';
 let first=await make('a',documentId);
 const second=await make('b','19700000000000000000000000000002');
 const object={id:'20000000000000000000000000000001',kind:'shape',shape:'rectangle',transform:[1,0,0,1,20,20],width:60,height:60,
  style:{fill:[1,1,1,1],stroke:[1,0,0,1],fillEnabled:true,strokeEnabled:false,strokeWidth:8,opacity:1}};
 const scene={version:1,objects:[object]};
 const read=async()=> (await first.exportSceneJson()).scene.objects[0];
 const enable=before=>({...before,style:{...before.style,strokeEnabled:true}});
 const patch=async(before,after)=>{
   const result=await first.applyScenePatch([{action:'update',before,after}],{basis:await first.readSceneBasis()});
   if(result.status!=='applied'||result.results[0].status!=='applied')throw Error('shape edit failed');
 };
 async function pixels(runtime){const png=await runtime.exportImage({format:'png',bounds:[0,0,100,100],background:[1,1,1,1]});const bitmap=await createImageBitmap(new Blob([png.bytes],{type:'image/png'}));const c=document.createElement('canvas');c.width=bitmap.width;c.height=bitmap.height;const ctx=c.getContext('2d');ctx.drawImage(bitmap,0,0);const data=ctx.getImageData(0,0,c.width,c.height).data;let red=0,dark=0;for(let i=0;i<data.length;i+=4){if(data[i]>150&&data[i+1]<90&&data[i+2]<90)red++;if(data[i]<80&&data[i+1]<80&&data[i+2]<80)dark++;}return {red,dark,width:bitmap.width,height:bitmap.height};}
 window.p0={async run(){
   const inserted=await first.importSceneJson(scene,{basis:await first.readSceneBasis()});
   if(inserted.status!=='applied'||inserted.results[0].status!=='applied')throw Error('import failed');
   const roundTrip=await read();
   const repeat=await first.importSceneJson(scene,{basis:inserted.basis});
   const disabled=await pixels(first);
   const cp={generation:inserted.generation,documentRevision:'1',recoveryFrontier:[8,1,16,1,24,1]};
   const saved=await first.captureSnapshot(cp);
   await first.close();
   first=await make('a',documentId,{bytes:saved.bytes,metadata:{...cp,checkpointDigest:saved.checkpointDigest,resourceBinding:'55'}});
   const reopened=await read(),reopenedImage=await pixels(first);
   await patch(reopened,enable(reopened));
   const enabled=await read(),enabledImage=await pixels(first);
   const control=await second.importSceneJsonAtomic({version:1,objects:[enable(object)]},{basis:await second.readSceneBasis()});
   if(control.status!=='applied')throw Error('control import failed');
   const controlImage=await pixels(second);
   await first.undo();
   const undone=await read(),undoImage=await pixels(first);
   await first.redo();
   return {object,roundTrip,reopened,disabled,reopenedImage,enabled,enabledImage,controlImage,undone,undoImage,
     redone:await read(),redoImage:await pixels(first),repeat:repeat.results[0].status,
     unchanged:inserted.generation===repeat.generation,build:first.readBuildInfo()};
 }};
}catch(e){window.p0error=String(e?.message||e);}
</script>`;

test('disabled stroke round trip and rendering after enable', {skip:!sdk&&'set AXIOM_P0_WEB_SDK to a built SDK',timeout:60000},async()=>{
  assert.ok(path.isAbsolute(sdk));const wasmSha256=createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex');
  await withBrowser({sdk,html},async({evaluate,browserVersion})=>{
    const result=await evaluate('window.p0.run().catch(error=>({error:String(error.stack||error)}))');
    assert.equal(result.error,undefined);
    const {object,roundTrip,reopened,disabled,enabled,enabledImage,controlImage}=result;
    assert.deepEqual(roundTrip,object);
    assert.equal(result.repeat,'alreadyApplied');
    assert.equal(result.unchanged,true);
    assert.deepEqual(reopened,object);
    assert.equal(disabled.red,0);
    assert.equal(disabled.dark,0);
    assert.deepEqual(result.reopenedImage,disabled);
    assert.deepEqual(enabled,{...object,style:{...object.style,strokeEnabled:true}});
    assert.deepEqual(enabledImage,controlImage);
    assert.ok(enabledImage.red>100);
    assert.equal(enabledImage.dark,0);
    assert.ok(enabledImage.width>=100 && enabledImage.height>=100);
    assert.deepEqual(result.undone,object);
    assert.deepEqual(result.undoImage,disabled);
    assert.deepEqual(result.redone,enabled);
    assert.deepEqual(result.redoImage,enabledImage);
    console.log(JSON.stringify({browser:browserVersion,wasmSha256,...result}));
  });
});
