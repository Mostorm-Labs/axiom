// Run from an external npm project after installing the two tarballs.
import assert from 'node:assert/strict';
import {readFile, mkdtemp, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StdioClientTransport} from '@modelcontextprotocol/sdk/client/stdio.js';
import {createLiveBridge,registerLiveTools} from '@mostorm/axiom-mcp';
import {validateSceneJson} from '@mostorm/axiom';
assert.equal(typeof registerLiveTools,'function');assert.equal(validateSceneJson({version:1,objects:[]}),true);
let allowed=true;const bridge=createLiveBridge({exportSceneJson:async()=>({ok:true}),importSceneJson:async()=>({status:'applied'}),applyScenePatch:async()=>({status:'applied'})},()=>allowed);
assert.equal((await bridge.read()).ok,true);allowed=false;await assert.rejects(bridge.read(),/LIVE_ACCESS_DENIED/);
const dir=await mkdtemp(path.join(tmpdir(),'mcp-pack-consumer-'));
const fixture=JSON.parse(await readFile(new URL('./login.axiom.json',import.meta.url),'utf8'));
const binary=path.resolve('node_modules/.bin/axiom-mcp');
const client=new Client({name:'isolated-consumer',version:'1'});
try {
 await client.connect(new StdioClientTransport({command:binary,args:['--directory',dir,'--target','source.axiom.json','--output','result.axiom.json'],stderr:'pipe'}));
 const call=async(name,args={})=>{const response=await client.callTool({name,arguments:args});if(response.isError)throw Error(response.content[0].text);return JSON.parse(response.content[0].text);};
 const empty=await call('new_board');
 const result=await call('patch_board',{revision:empty.revision,changes:fixture.objects.map(after=>({action:'add',after}))});
 assert.equal(result.results.length,fixture.objects.length);
 assert.equal((await call('save_as',{revision:result.revision})).status,'saved');
 assert.deepEqual(JSON.parse(await readFile(path.join(dir,'result.axiom.json'),'utf8')),fixture);
 await assert.rejects(call('save_as',{revision:result.revision}));
 const reopened=new Client({name:'reopened-consumer',version:'1'});
 try {
  await reopened.connect(new StdioClientTransport({command:binary,args:['--directory',dir,'--target','result.axiom.json'],stderr:'pipe'}));
  const answer=await reopened.callTool({name:'open_board',arguments:{}});assert.notEqual(answer.isError,true);
  assert.deepEqual(JSON.parse(answer.content[0].text).scene,fixture);
 }finally{await reopened.close();}
} finally {await client.close();await rm(dir,{recursive:true,force:true});}
console.log('PASS: installed bin, stdio scene creation/save/readback, duplicate rejection and public live entry');
