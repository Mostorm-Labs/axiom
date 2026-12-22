import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {createTransportController} from '../../sdk/api/internal/transport.mjs';
import {SDK_VERSION} from '../../sdk/api/axiom.mjs';

// Runs the portable controller against a real native Session, without input simulation.
const child=spawn(process.argv[2],[],{stdio:['pipe','pipe','inherit']});
const lines=createInterface({input:child.stdout});const waiting=[];
lines.on('line',line=>waiting.shift()?.(JSON.parse(line)));
const raw=(command,args={},bytes)=>new Promise(resolve=>{
  waiting.push(result=>{if(result.bytes)result.bytes=new Uint8Array(result.bytes);resolve(result);});
  child.stdin.write(JSON.stringify({request:{command,...args},bytes:bytes?Array.from(bytes):[]})+'\n');
});
try {
  assert.equal((await raw('open',{documentId:'19300000000000000000000000000005',builtinFonts:true})).ok,true);
  const sdk=createTransportController({owner:'programmatic-native',version:SDK_VERSION,request:raw,subscribe(){return()=>{};},close:()=>raw('close')});
  await sdk.multi.setPermission('localSingleUser');
  const before=await sdk.readState();
  const stroke=await sdk.submitStroke({brush:{size:4,color:[0,0,1,1]},samples:[{x:10,y:20,tMs:0},{x:40,y:50,tMs:16}]});
  assert.equal(stroke.objectId.length,32);assert.equal(stroke.commit.operationId.length,32);
  const a=await sdk.createShape({kind:'rectangle',bounds:{x:80,y:80,width:40,height:30}});
  const b=await sdk.createShape({kind:'ellipse',bounds:{x:160,y:80,width:40,height:30}});
  let state=await sdk.readState();assert.deepEqual(state.selected,before.selected);
  assert.equal((await sdk.queryObjects({kinds:['shape']})).objects.length,2);
  const style=await sdk.styleObjects({objectIds:[a.objectId,b.objectId],patch:{opacity:.5},generation:state.generation});assert(style.changed);
  state=await sdk.readState();assert((await sdk.orderObjects({objectIds:[a.objectId],placement:'front',generation:state.generation})).changed);
  state=await sdk.readState();assert((await sdk.transformObjects({objectIds:[a.objectId],matrix:[1,0,0,1,10,0],generation:state.generation})).changed);
  assert.equal((await sdk.erasePath({points:[[1,1],[2,2]],diameter:1})).changed,false);
  await sdk.undo();await sdk.redo();assert.deepEqual((await sdk.readState()).selected,before.selected);
  const text=await sdk.createTextObject({x:15,y:120,width:100,content:'Start'});
  state=await sdk.readState();assert((await sdk.updateTextObject({objectId:text.objectId,content:'Done',generation:state.generation})).changed);
  assert.equal((await sdk.readTextObject(text.objectId)).content,'Done');
  const sticky=await sdk.createSticky({x:200,y:100,size:50,preserveSelection:true});
  state=await sdk.readState();const note=await sdk.updateStickyText({objectId:sticky.objectId,content:'Note',generation:state.generation});
  assert(note.changed&&note.childId);assert.equal((await sdk.readTextObject(note.childId)).content,'Note');
  assert.deepEqual((await sdk.readState()).selected,before.selected);
  await sdk.close();console.log('Native controller programmatic commands PASS');
} finally {
  child.stdin.end();await new Promise(resolve=>child.once('exit',resolve));
}
