import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {createTransportController} from '../../sdk/api/internal/transport.mjs';
import {SDK_VERSION} from '../../sdk/api/axiom.mjs';
const child=spawn(process.argv[2],[],{stdio:['pipe','pipe','inherit']});
const lines=createInterface({input:child.stdout}),waiting=[];
lines.on('line',line=>waiting.shift()?.(JSON.parse(line)));
const raw=(command,args={},bytes)=>new Promise(resolve=>{waiting.push(r=>{if(r.bytes)r.bytes=new Uint8Array(r.bytes);resolve(r);});child.stdin.write(JSON.stringify({request:{command,...args},bytes:bytes?Array.from(bytes):[]})+'\n');});
const request=async(...args)=>{const r=await raw(...args);assert(r.ok,JSON.stringify(r));return r;};
try{
 await request('open',{documentId:'f'.repeat(32),builtinFonts:true});
 const c=createTransportController({owner:'shape-native',version:SDK_VERSION,request:raw,subscribe(){return()=>{};},close:()=>request('close')});
 assert.equal((await c.readBuildInfo()).features.shapeTypeChange,1);await c.multi.setPermission('localSingleUser');await c.selectShape('rectangle');
 for(const [phase,t] of [[0,10000000],[2,20000000]])await request('pointer',{source:1,pointer:1,timestampNs:t,phase,x:40,y:40,pressure:.5,pressureAvailable:false});
 const first=await c.readSelectedShapeType();assert.equal(first.kind,'rectangle');assert(first.canChange);
 assert.equal((await c.changeShapeType('rectangle',first.stamp)).changed,false);
 await assert.rejects(c.changeShapeType('triangle',{...first.stamp,owner:'foreign'}),e=>e.code==='WRONG_RUNTIME');
 for(const kind of ['ellipse','triangle','diamond','parallelogram','rectangle']){const before=await c.readSelectedShapeType();const result=await c.changeShapeType(kind,before.stamp);assert(result.changed);assert.equal((await c.readSelectedShapeType()).objectId,first.objectId);assert.equal((await c.readSelectedShapeType()).kind,kind);await assert.rejects(c.changeShapeType('ellipse',before.stamp),e=>e.code==='STALE_SELECTION');await c.undo();assert.equal((await c.readSelectedShapeType()).kind,before.kind);await c.redo();assert.equal((await c.readSelectedShapeType()).kind,kind);}
 await c.close();console.log('Native Session + shared Controller shape change PASS');
}finally{child.stdin.end();}
