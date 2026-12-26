// Real MCP SDK stdio client; isolated synthetic Scene files and explicit rollback.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {mkdtemp, mkdir, readFile, realpath, rm, writeFile} from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import {performance} from 'node:perf_hooks';
import {fileURLToPath, pathToFileURL} from 'node:url';
const [sdkPath, nativePath, serverPath, fixturePath, workPath, countArg='100'] = process.argv.slice(2);
if (!workPath) throw Error('usage: node compare.mjs <MCP SDK root> <native executable> <TS server.js> <scene fixture> <existing temp parent> [iterations]');
const count=Number(countArg); assert(Number.isInteger(count) && count>=1 && count<=10000);
const sdk=await realpath(sdkPath), native=await realpath(nativePath), server=await realpath(serverPath), fixture=await realpath(fixturePath);
const {Client}=await import(pathToFileURL(path.join(sdk,'dist/esm/client/index.js')));
const {StdioClientTransport}=await import(pathToFileURL(path.join(sdk,'dist/esm/client/stdio.js')));
const relay=fileURLToPath(new URL('./drop-response.mjs',import.meta.url));
const dir=await realpath(await mkdtemp(path.join(await realpath(workPath),'w13-')));
const source=await readFile(fixture), initial=JSON.parse(source);
const sha=bytes=>createHash('sha256').update(bytes).digest('hex');
const parse=r=>{assert(!r.isError,JSON.stringify(r));return JSON.parse(r.content[0].text);};
const quantiles=values=>{const a=[...values].sort((x,y)=>x-y), q=p=>Number(a[Math.ceil(a.length*p)-1].toFixed(3));return {n:a.length,p50_ms:q(.5),p95_ms:q(.95),p99_ms:q(.99)};};
const commands={native:[native,'mcp'],typescript:[process.execPath,server]};
async function connect(label,directory,target,output,dropLog) {
  let [command,...args]=commands[label]; args.push('--directory',directory,'--target',target);
  if(output)args.push('--output',output);
  if(dropLog){args=[relay,dropLog,command,...args];command=process.execPath;}
  const client=new Client({name:'axiom-w13-sdk-client',version:'1.0.0'});
  await client.connect(new StdioClientTransport({command,args,stderr:'inherit'}));return client;
}
const call=(c,name,args={})=>c.callTool({name,arguments:args});
const results={};
try {
 for(const label of ['native','typescript']) {
  const target=path.join(dir,label); await mkdir(target); await writeFile(path.join(target,'source.axiom.json'),source);
  const client=await connect(label,target,'source.axiom.json','saved.axiom.json');
  try {
   const names=(await client.listTools()).tools.map(t=>t.name).sort();
   const opened=parse(await call(client,'open_board')); assert.deepEqual(opened.scene,initial);
   let revision=opened.revision, scene=structuredClone(initial);const patch=[],read=[];
   for(let i=0;i<count;i++) {
    const before=structuredClone(scene.objects[0]), after=structuredClone(before);after.transform[4]+=1;
    let start=performance.now();const changed=parse(await call(client,'patch_board',{revision,changes:[{action:'update',before,after}]}));patch.push(performance.now()-start);
    revision=changed.revision;scene.objects[0]=after;
    start=performance.now();const actual=parse(await call(client,'query_draft'));read.push(performance.now()-start);
    assert.equal(actual.revision,revision);assert.deepEqual(actual.scene,scene);
   }
   const stale=await call(client,'patch_board',{revision:'foreign',changes:[]});assert(stale.isError);assert.equal(stale.content[0].text,'STALE');
   const invalid=await call(client,'patch_board',{revision,changes:'bad'});assert(invalid.isError);
   const invalidText=invalid.content[0].text;assert(label==='native'?invalidText==='INVALID_ARGUMENTS':invalidText.startsWith('MCP error -32602: Input validation error:'));
   parse(await call(client,'save_as',{revision}));assert.deepEqual(JSON.parse(await readFile(path.join(target,'saved.axiom.json'))),scene);
   const duplicate=await call(client,'save_as',{revision});assert(duplicate.isError);assert.equal(duplicate.content[0].text,'OUTPUT_EXISTS');
   assert.deepEqual(await readFile(path.join(target,'source.axiom.json')),source);
   results[label]={rounds:count,patch:quantiles(patch),read:quantiles(read),tools:names,errors:{stale:'STALE',invalid:invalidText,duplicate:'OUTPUT_EXISTS'},finalSceneSha256:sha(JSON.stringify(scene))};
  } finally {await client.close();}
 }
 assert.equal(results.native.finalSceneSha256,results.typescript.finalSceneSha256);
 const fault=path.join(dir,'fault');await mkdir(fault);await writeFile(path.join(fault,'source.axiom.json'),source);
 const log=path.join(fault,'relay.log');const failing=await connect('native',fault,'source.axiom.json','saved.axiom.json',log);
 let after;
 try {
  const opened=parse(await call(failing,'open_board'));const before=opened.scene.objects[0];after=structuredClone(before);after.transform[4]+=7;
  const updated=parse(await call(failing,'patch_board',{revision:opened.revision,changes:[{action:'update',before,after}]}));
  let timedOut=false;try {await failing.callTool({name:'save_as',arguments:{revision:updated.revision}},undefined,{timeout:1500});} catch (e) {timedOut=true;assert.equal(e.code,-32001);}assert(timedOut);
  assert.equal(await readFile(log,'utf8'),'forwarded save\ndropped save response\n');
  const read=parse(await call(failing,'query_draft'));assert.equal(read.revision,updated.revision);
  const expected=structuredClone(initial);expected.objects[0]=after;
  assert.deepEqual(read.scene,expected);
  assert.deepEqual(JSON.parse(await readFile(path.join(fault,'saved.axiom.json'),'utf8')),expected);
  assert.deepEqual(await readFile(path.join(fault,'source.axiom.json')),source);
 } finally {await failing.close();}
 const fallback=await connect('typescript',fault,'saved.axiom.json');
 try {
  const reopened=parse(await call(fallback,'open_board')),expected=structuredClone(initial);expected.objects[0]=after;
  assert.deepEqual(reopened.scene,expected);
  assert.equal(reopened.sourceVersion,sha(await readFile(path.join(fault,'saved.axiom.json'))));
 } finally {await fallback.close();}
 console.log(JSON.stringify({platform:process.platform,architecture:process.arch,node:process.version,client:'@modelcontextprotocol/sdk Client and StdioClientTransport',nativeSha256:sha(await readFile(native)),typescriptServerSha256:sha(await readFile(server)),fixtureSha256:sha(source),results,rollback:'native save response deliberately dropped after server response; no replay; inspect live draft and saved file, stop native, open saved file through TypeScript',limitations:'synthetic Scene draft, local files; injected response loss, no Runtime document or production client UI'},null,2));
} finally {await rm(dir,{recursive:true,force:true});}
