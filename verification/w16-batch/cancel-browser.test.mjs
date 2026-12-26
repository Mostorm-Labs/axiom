import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {readFile} from 'node:fs/promises';
import {withBrowser} from '../mcp-p0-e2e/browser-harness.mjs';

const sdk=process.env.AXIOM_W16_WEB_SDK;
const html=`<!doctype html><div id="board" style="width:600px;height:400px"></div><script type="module">
import {createController} from '/sdk/axiom.mjs';
try {
 const c=await createController({mount:document.getElementById('board'),documentId:'19300000000000000000000000000051',permission:'localSingleUser'});
 const shape=(id,x)=>({id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,x,30],width:30,height:30,style:{fill:[1,0,0,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:1,opacity:1}});
 window.p0={async run(){
  const a=shape('19400000000000000000000000000051',30),b=shape('19400000000000000000000000000052',90);
  const initial=await c.exportSceneJson();let reads=0;
  const signal={get aborted(){return ++reads>=7;}};
  const result=await c.applyScenePatch([{action:'add',after:a},{action:'add',after:b}],{basis:initial.basis,signal});
  const after=await c.exportSceneJson();
  const aborted=new AbortController();aborted.abort();
  const stopped=await c.importSceneJson({version:1,objects:[b]},{basis:after.basis,signal:aborted.signal});
  const unchanged=await c.exportSceneJson();
  await c.undo();const undo=await c.exportSceneJson();
  await c.redo();const redo=await c.exportSceneJson();
  const info=await c.readBuildInfo();await c.close();
  return {info,result,after,stopped,unchanged,undo,redo};
 }};
}catch(e){window.p0error=String(e?.stack||e);}
</script>`;

test('real Web Runtime retains the committed prefix after cooperative cancellation', {timeout:120000},async()=>{
  assert.ok(sdk,'set AXIOM_W16_WEB_SDK to the matching task build');
  const wasm=createHash('sha256').update(await readFile(sdk+'/axiom.wasm')).digest('hex');
  await withBrowser({sdk,html},async({evaluate,browserVersion})=>{
    const r=await evaluate('window.p0.run()');
    assert.equal(r.info.features.sceneIncrementalCancellation,1);
    assert.equal(r.result.status,'failed');assert.equal(r.result.results.length,1);
    assert.deepEqual(r.result.failed,{index:1,id:'19400000000000000000000000000052',code:'CANCELLED',outcome:'rejected'});
    assert.deepEqual(r.after.scene.objects.map(x=>x.id),['19400000000000000000000000000051']);
    assert.equal(r.stopped.failed.code,'CANCELLED');assert.deepEqual(r.unchanged.scene,r.after.scene);
    assert.equal(r.undo.scene.objects.length,0);assert.deepEqual(r.redo.scene,r.after.scene);
    console.log(JSON.stringify({browserVersion,wasm,build:r.info,result:r.result}));
  });
});
