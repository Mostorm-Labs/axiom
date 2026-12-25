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
 const make=async(id,documentId)=>createRuntime({mount:document.getElementById(id),documentId,permission:'localSingleUser'});
 const first=await make('a','19700000000000000000000000000001'),second=await make('b','19700000000000000000000000000002');
 const object={id:'20000000000000000000000000000001',kind:'shape',shape:'rectangle',transform:[1,0,0,1,20,20],width:60,height:60,
  style:{fill:[1,1,1,1],stroke:[1,0,0,1],fillEnabled:true,strokeEnabled:false,strokeWidth:8,opacity:1}};
 async function importOne(runtime){const r=await runtime.importSceneJson({version:1,objects:[object]},{basis:await runtime.readSceneBasis()});if(r.status!=='applied'||r.results[0].status!=='applied')throw Error('import failed');return (await runtime.exportSceneJson()).scene.objects[0];}
 async function enable(runtime,before,restore){const after={...before,style:{...before.style,strokeEnabled:true,...(restore?{stroke:object.style.stroke,strokeWidth:object.style.strokeWidth}:{})}};
  const r=await runtime.applyScenePatch([{action:'update',before,after}],{basis:await runtime.readSceneBasis()});if(r.status!=='applied'||r.results[0].status!=='applied')throw Error('enable failed');return (await runtime.exportSceneJson()).scene.objects[0];}
 async function pixels(runtime){const png=await runtime.exportImage({format:'png',bounds:[0,0,100,100],background:[1,1,1,1]});const bitmap=await createImageBitmap(new Blob([png.bytes],{type:'image/png'}));const c=document.createElement('canvas');c.width=bitmap.width;c.height=bitmap.height;const ctx=c.getContext('2d');ctx.drawImage(bitmap,0,0);const data=ctx.getImageData(0,0,c.width,c.height).data;let red=0,dark=0;for(let i=0;i<data.length;i+=4){if(data[i]>150&&data[i+1]<90&&data[i+2]<90)red++;if(data[i]<80&&data[i+1]<80&&data[i+2]<80)dark++;}return {red,dark,width:bitmap.width,height:bitmap.height};}
 window.p0={async run(){const a=await importOne(first),b=await importOne(second);const disabled=await pixels(first);const enabledDefault=await enable(first,a,false),enabledOriginal=await enable(second,b,true);return {inputStyle:object.style,roundTripStyle:a.style,enabledDefault:enabledDefault.style,enabledOriginal:enabledOriginal.style,disabled,defaultImage:await pixels(first),restoredImage:await pixels(second),build:first.readBuildInfo()};}};
}catch(e){window.p0error=String(e?.message||e);}
</script>`;

test('disabled stroke round trip and rendering after enable', {skip:!sdk&&'set AXIOM_P0_WEB_SDK to a built SDK',timeout:60000},async()=>{
  assert.ok(path.isAbsolute(sdk));const wasmSha256=createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex');
  await withBrowser({sdk,html},async({evaluate,browserVersion})=>{
    const result=await evaluate('window.p0.run()');
    assert.equal(result.roundTripStyle.strokeEnabled,false);
    assert.notDeepEqual(result.roundTripStyle.stroke,result.inputStyle.stroke);
    assert.notEqual(result.roundTripStyle.strokeWidth,result.inputStyle.strokeWidth);
    assert.equal(result.disabled.red,0);
    assert.equal(result.enabledDefault.strokeEnabled,true);assert.equal(result.enabledOriginal.strokeEnabled,true);
    assert.equal(result.defaultImage.red,0);assert.ok(result.restoredImage.red>100);
    assert.ok(result.defaultImage.dark>0);
    assert.ok(result.defaultImage.width>=100 && result.defaultImage.height>=100);
    assert.deepEqual([result.restoredImage.width,result.restoredImage.height],[result.defaultImage.width,result.defaultImage.height]);
    console.log(JSON.stringify({browser:browserVersion,wasmSha256,...result}));
  });
});
