import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {createTransportController} from '../../sdk/api/internal/transport.mjs';
import {SDK_VERSION, SDK_SEMVER} from '../../sdk/api/axiom.mjs';
const child=spawn(process.argv[2],[],{stdio:['pipe','pipe','inherit']});
const lines=createInterface({input:child.stdout});const waiting=[];
lines.on('line',line=>waiting.shift()?.(JSON.parse(line)));
const raw=(command,args={},bytes)=>new Promise(resolve=>{waiting.push(r=>{if(r.bytes)r.bytes=new Uint8Array(r.bytes);resolve(r);});child.stdin.write(JSON.stringify({request:{command,...args},bytes:bytes?Array.from(bytes):[]})+'\n');});
const request=async(...args)=>{const r=await raw(...args);assert(r.ok,JSON.stringify(r));return r;};
try{
 await request('open',{documentId:'a'.repeat(32),builtinFonts:true});
 const c=createTransportController({owner:'real-session',version:SDK_VERSION,request:raw,subscribe(){return ()=>{};},close:()=>request('close')});
 const build=await c.readBuildInfo();
 assert.equal(build.sdkSemver,SDK_SEMVER);assert.equal(build.sdkVersion,build.sdkSemver+'.'+build.buildNumber);assert(Number.isSafeInteger(build.buildNumber));
 assert.equal((await c.readState()).documentId,'a'.repeat(32));
 await c.selectBrush('crayon-wax-v1',3);assert.equal((await c.readBrushConfig()).family,4);
 await c.selectTool('partialEraser');assert.equal((await c.readState()).eraserMode,2);
 await c.selectShape('rectangle');
 for(const [phase,x] of [[0,40],[1,100],[2,120]])await request('pointer',{source:1,pointer:1,timestampNs:(phase+1)*10000000,phase,x,y:80+phase*20,pressure:.5,pressureAvailable:false});
 assert.equal((await c.readState()).objects,1);await c.undo();assert.equal((await c.readState()).objects,0);await c.redo();assert.equal((await c.readState()).objects,1);
 await c.multi.setPermission('localSingleUser');
 let clipboardTime=100000000;
 const selectRectangle=async()=>{await c.selectTool('select');for(const phase of [0,2])await request('pointer',{source:1,pointer:2,timestampNs:clipboardTime+=10000000,phase,x:80,y:100,pressure:0,pressureAvailable:false});};
 await selectRectangle();
 const copied=await c.copySelection();assert(copied.bytes.byteLength>0);assert.equal(copied.stamp.token.length,8);assert.equal(copied.objectCount,1);
 await assert.rejects(c.cutSelection({...copied.stamp,owner:'foreign-session'}),e=>e.code==='WRONG_RUNTIME');
 await c.duplicateSelection();assert.equal((await c.readState()).objects,2);await c.undo();assert.equal((await c.readState()).objects,1);
 await c.pasteObjects(copied.bytes,{offset:[40,24]});assert.equal((await c.readState()).objects,2);await c.undo();assert.equal((await c.readState()).objects,1);
 await assert.rejects(c.cutSelection(copied.stamp),e=>e.code==='STALE_CLIPBOARD');assert.equal((await c.readState()).objects,1);
 await selectRectangle();const fresh=await c.copySelection();await c.cutSelection(fresh.stamp);assert.equal((await c.readState()).objects,0);await c.undo();assert.equal((await c.readState()).objects,1);
 const state=await c.readState();const snapshot=await c.captureSnapshot({generation:state.generation,documentRevision:'9007199254740993',recoveryFrontier:[8,1,16,1,24,1]});assert(snapshot.bytes.byteLength>0);
 const table=await c.table.create({rows:2,columns:2,x:200,y:200});assert((await c.table.read(table.objectId)).available);await c.text.finish();await c.undo();
 await c.text.create(180,100,200);await c.text.replace('Hello');assert.equal((await c.text.read()).projection.length,5);await c.text.finish();
 await c.text.create(230, 145, 200);
 const edit = () => c.text.read();
 const sendIME = async (kind, fields = {}) => {
   const current = await edit();
   return raw('textInput', {
     kind, token: current.token, sequence: current.sequence, range: current.replacement,
     composition: current.composition, ...fields,
   });
 };
 const editing = await edit();
 assert.equal((await sendIME(0, {composition: '1', range: editing.selection})).status, 2);
 assert.equal((await sendIME(1, {units: [0x6c49], preeditSelection: [1, 0]})).status, 2);
 assert.deepEqual((await edit()).projection, []);
 assert.deepEqual((await edit()).preedit, [0x6c49]);
 assert.equal((await sendIME(1, {token: {...editing.token, session: '0'}, units: [0x5b57]})).ok, false);
 assert.equal((await sendIME(1, {units: [-1]})).ok, false);
 assert.equal((await sendIME(2, {units: [0x5b57]})).status, 3);
 assert.deepEqual((await edit()).projection, [0x5b57]);
 assert.equal((await edit()).composition, '0');
 assert.equal((await sendIME(0, {composition: '2', range: [1, 0]})).status, 2);
 assert.equal((await sendIME(1, {units: [0x6c49]})).status, 2);
 assert.equal((await sendIME(3)).status, 2);
 assert.deepEqual((await edit()).projection, [0x5b57]);
 await c.text.finish();
 const sticky=await c.createSticky({size:80,x:260,y:200});assert.match(sticky.objectId,/^[0-9a-f]{32}$/);
 const connector=await c.createConnector({start:{point:[20,350]},end:{point:[200,380]},routing:1});assert.match(connector.objectId,/^[0-9a-f]{32}$/);assert.notEqual(sticky.objectId,connector.objectId);
 await c.close();console.log('Native transport → real Session/Runtime: clipboard, stamps, tools, brush, pointer, History, snapshot, text PASS');
}finally{child.stdin.end();await new Promise(r=>child.once('exit',r));}
