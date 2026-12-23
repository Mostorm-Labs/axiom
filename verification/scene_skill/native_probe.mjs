// Disposable native Session probe; pass a matching prebuilt axiom_native_transport_host.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {createTransportController} from '../../sdk/api/internal/transport.mjs';
import {SDK_VERSION} from '../../sdk/api/axiom.mjs';

if (!process.argv[2]) throw new Error('Pass a matching axiom_native_transport_host path');
const scene=JSON.parse(await readFile(new URL('../../skills/axiom-scene/assets/login.axiom.json',import.meta.url)));
const child=spawn(process.argv[2],[],{stdio:['pipe','pipe','inherit']});
const waiting=[];
createInterface({input:child.stdout}).on('line',line=>waiting.shift()(JSON.parse(line)));
const raw=(command,args={},bytes)=>new Promise(resolve=>{
  waiting.push(resolve);
  child.stdin.write(JSON.stringify({request:{command,...args},bytes:bytes?Array.from(bytes):[]})+'\n');
});
try {
  assert.equal((await raw('open',{documentId:'19600000000000000000000000000019',builtinFonts:true})).ok,true);
  const sdk=createTransportController({owner:'scene-skill-native-probe',version:SDK_VERSION,request:raw,subscribe(){return()=>{};},close:()=>raw('close')});
  console.log('buildInfo',JSON.stringify(await sdk.readBuildInfo()));
  await sdk.multi.setPermission('localSingleUser');
  const defaults=await sdk.text.readCreationDefaults();
  const catalog=await sdk.text.fonts();
  const probe=await sdk.createTextObject({x:0,y:0,width:160,content:'Font probe'});
  const initial=(await sdk.readPlainText(probe.objectId)).fontId;
  assert(catalog.entries.some(entry=>entry.id===initial));
  assert(scene.objects.filter(o=>o.kind==='text').every(o=>o.fontId===initial));
  const other=catalog.entries.find(entry=>entry.id!==initial);
  assert(other, 'builtinFonts must provide a second face for this regression');
  await sdk.text.setCreationDefaults({...defaults,font:other.id});
  assert.equal((await sdk.text.readCreationDefaults()).font,other.id);
  const second=await sdk.createTextObject({x:0,y:20,width:160,content:'Another probe'});
  assert.equal((await sdk.readPlainText(second.objectId)).fontId,initial);
  await assert.rejects(sdk.createTextObject({x:0,y:40,width:160,content:'Mismatch',expectedFont:other.id}));
  const imported=await sdk.importSceneJson(scene,{basis:await sdk.readSceneBasis()});
  assert.equal(imported.status,'applied'); assert(imported.results.every(item=>item.status==='applied'));
  const links=scene.objects.filter(o=>o.kind==='connector');
  const first=await sdk.readConnector(links[0].id);
  assert.deepEqual(first.route[0],[200,112]); assert.deepEqual(first.route.at(-1),[270,112]);
  assert.equal(first.routing,1); assert.equal(first.startMarker,1); assert.equal(first.endMarker,2);
  assert.equal(first.startArrow,false); assert.equal(first.endArrow,true);
  // Exercise every public numeric value, and all four anchor geometries.
  const firstShape=scene.objects.find(o=>o.kind==='shape');
  const anchors=[[110,80],[200,112],[110,144],[20,112]];
  for(let i=0;i<5;i++) {
    const link=structuredClone(links[0]);
    link.id=`1960000000000000000000000000000${i+1}`;
    link.start.port=(i%4)+1; link.routing=(i%3)+1;
    link.startMarker=i+1; link.endMarker=i+1;
    const added=await sdk.applyScenePatch([{action:'add',after:link}],{basis:await sdk.readSceneBasis()});
    assert.equal(added.status,'applied');
    const value=await sdk.readSimpleConnector(link.id);
    assert.equal(value.start.port,link.start.port); assert.equal(value.routing,link.routing);
    assert.equal(value.startMarker,i+1); assert.equal(value.endMarker,i+1);
    if (i<4) {
      // Geometry is also checked with straight routing to avoid deferred routing.
      if(value.routing!==1) {
        // A route change is outside the #194 Scene patch subset; use SDK command.
        await sdk.setConnectorRouting({objectId:link.id,routing:1,generation:(await sdk.readState()).generation});
      }
      const route=await sdk.readConnector(link.id);
      assert.equal(route.start.objectId,firstShape.id); assert.deepEqual(route.route[0],anchors[i]);
    }
  }
  const before=await sdk.exportSceneJson();
  const moved=scene.objects.find(o=>o.kind==='shape');
  await sdk.transformObjects({objectIds:[moved.id],matrix:[1,0,0,1,40,30],generation:before.generation});
  const afterMove=await sdk.exportSceneJson();
  const movedLink=await sdk.readConnector(links[0].id);
  assert.deepEqual(movedLink.route[0],[240,142]); assert.equal(movedLink.start.objectId,moved.id);
  const label=afterMove.scene.objects.find(o=>o.kind==='text' && o.content==='Verify identity');
  const after={...label,content:'Verify account'};
  const result=await sdk.applyScenePatch([{action:'update',before:label,after}],{basis:afterMove.basis});
  assert.equal(result.status,'applied');
  const final=await sdk.exportSceneJson();
  assert.deepEqual(final.scene.objects,afterMove.scene.objects.map(o=>o.id===label.id?after:o));
  console.log('PASS: initial font probe, interactive-default distinction, mismatch, sample import, port/arrow geometry, move and targeted patch');
  await sdk.close();
} finally {
  child.stdin.end(); await new Promise(resolve=>child.once('exit',resolve));
}
