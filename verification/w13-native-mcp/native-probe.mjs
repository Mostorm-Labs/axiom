// Standalone Native-only evidence; never substitutes for a cross-entry comparison.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {mkdtemp,readFile,realpath,rm,writeFile} from 'node:fs/promises';
import path from 'node:path';
import {performance} from 'node:perf_hooks';
import {fileURLToPath,pathToFileURL} from 'node:url';
const [sdkArg,nativeArg,fixtureArg,parentArg,countArg='100']=process.argv.slice(2);
if(!parentArg) throw Error('usage: node native-probe.mjs <MCP SDK root> <native executable> <scene fixture> <existing temp parent> [iterations]');
const count=Number(countArg);assert(Number.isInteger(count)&&count>0&&count<=10000);
const sdk=await realpath(sdkArg),native=await realpath(nativeArg),fixture=await realpath(fixtureArg);
const {Client}=await import(pathToFileURL(path.join(sdk,'dist/esm/client/index.js')));
const {StdioClientTransport}=await import(pathToFileURL(path.join(sdk,'dist/esm/client/stdio.js')));
const relay=fileURLToPath(new URL('./drop-response.mjs',import.meta.url));
const dir=await realpath(await mkdtemp(path.join(await realpath(parentArg),'w13-native-')));
const source=await readFile(fixture),initial=JSON.parse(source),sha=x=>createHash('sha256').update(x).digest('hex');
const parse=r=>{assert(!r.isError,JSON.stringify(r));return JSON.parse(r.content[0].text);};
const quantiles=x=>{const a=[...x].sort((a,b)=>a-b),q=p=>Number(a[Math.ceil(a.length*p)-1].toFixed(3));return {n:a.length,p50_ms:q(.5),p95_ms:q(.95),p99_ms:q(.99)};};
async function connect(target,output,log) {
 let command=native,args=['mcp','--directory',dir,'--target',target,'--output',output];
 if(log){args=[relay,log,command,...args];command=process.execPath;}
 const c=new Client({name:'w13-native-sdk-client',version:'1'});
 await c.connect(new StdioClientTransport({command,args,stderr:'inherit'}));return c;
}
const call=(c,name,args={})=>c.callTool({name,arguments:args});
try {
 await writeFile(path.join(dir,'source.axiom.json'),source);
 let names, scene, patch=[], read=[];
 const c=await connect('source.axiom.json','saved.axiom.json');
 try {
  names=(await c.listTools()).tools.map(t=>t.name).sort();
  assert.deepEqual(names,['check_source','create_board','new_board','open_board','patch_board','query_board','query_draft','render_draft','save_as']);
  const opened=parse(await call(c,'open_board'));assert.deepEqual(opened.scene,initial);let revision=opened.revision;scene=structuredClone(initial);
  for(let i=0;i<count;i++) {
   const before=structuredClone(scene.objects[0]),after=structuredClone(before);after.transform[4]+=1;
   let start=performance.now();const updated=parse(await call(c,'patch_board',{revision,changes:[{action:'update',before,after}]}));patch.push(performance.now()-start);
   revision=updated.revision;scene.objects[0]=after;start=performance.now();const result=parse(await call(c,'query_draft'));read.push(performance.now()-start);
   assert.equal(result.revision,revision);assert.deepEqual(result.scene,scene);
  }
  for(const [args,expected] of [[{revision:'foreign',changes:[]},'STALE'],[{revision,changes:'bad'},'INVALID_ARGUMENTS']]) {
   const result=await call(c,'patch_board',args);assert(result.isError);assert.equal(result.content[0].text,expected);
  }
  parse(await call(c,'save_as',{revision}));assert.deepEqual(JSON.parse(await readFile(path.join(dir,'saved.axiom.json'))),scene);
  const exists=await call(c,'save_as',{revision});assert(exists.isError);assert.equal(exists.content[0].text,'OUTPUT_EXISTS');
 } finally {await c.close();}
 const log=path.join(dir,'relay.log'),f=await connect('source.axiom.json','fault.axiom.json',log);
 let savedHash;
 try {
  const opened=parse(await call(f,'open_board')),before=opened.scene.objects[0],after=structuredClone(before);after.transform[4]+=7;
  const changed=parse(await call(f,'patch_board',{revision:opened.revision,changes:[{action:'update',before,after}]}));
  let timeout=false;try {await f.callTool({name:'save_as',arguments:{revision:changed.revision}},undefined,{timeout:1500});} catch(e) {timeout=true;assert.equal(e.code,-32001);}
  assert(timeout);assert.equal(await readFile(log,'utf8'),'forwarded save\ndropped save response\n');
  const expected=structuredClone(initial);expected.objects[0]=after;
  const actual=parse(await call(f,'query_draft'));assert.equal(actual.revision,changed.revision);assert.deepEqual(actual.scene,expected);
  const bytes=await readFile(path.join(dir,'fault.axiom.json'));savedHash=sha(bytes);assert.deepEqual(JSON.parse(bytes),expected);
 } finally {await f.close();}
 assert.deepEqual(await readFile(path.join(dir,'source.axiom.json')),source);
 console.log(JSON.stringify({platform:process.platform,architecture:process.arch,node:process.version,client:'official MCP SDK Client and StdioClientTransport',nativeSha256:sha(await readFile(native)),fixtureSha256:sha(source),tools:names,rounds:count,patch:quantiles(patch),read:quantiles(read),finalSceneSha256:sha(JSON.stringify(scene)),faultFileSha256:savedHash,fault:'one forwarded save; actual response dropped; timeout; live draft and saved file read back before close; no replay',limitations:'Native only; no TypeScript fallback, production UI or power-loss qualification'},null,2));
} finally {await rm(dir,{recursive:true,force:true});}
