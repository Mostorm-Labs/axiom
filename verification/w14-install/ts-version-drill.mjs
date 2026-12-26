// Installed old/new/old TS MCP file interchange; it is Scene draft evidence,
// not a Runtime document or a Live test. All files and HOME are disposable.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {mkdir,readFile,realpath,writeFile} from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
const [oldArg,newArg,fixtureArg,outputArg]=process.argv.slice(2);
if(!outputArg)throw Error('usage: ts-version-drill.mjs OLD_CONSUMER NEW_CONSUMER FIXTURE NEW_OUTPUT');
const old=await realpath(oldArg),next=await realpath(newArg),fixture=await realpath(fixtureArg),out=path.resolve(outputArg);await mkdir(out,{mode:0o700});
const home=path.join(out,'home');await mkdir(home,{mode:0o700});
const modules=path.join(next,'node_modules/@modelcontextprotocol/sdk/dist/esm/client');
const {Client}=await import(pathToFileURL(path.join(modules,'index.js')));
const {StdioClientTransport}=await import(pathToFileURL(path.join(modules,'stdio.js')));
const source=await readFile(fixture),initial=JSON.parse(source),hash=x=>createHash('sha256').update(x).digest('hex');
await writeFile(path.join(out,'source.axiom.json'),source,{flag:'wx'});await writeFile(path.join(out,'sentinel.txt'),'unchanged',{flag:'wx'});
let scene=initial;
async function phase(label,consumer,target,output){
  const server=path.join(consumer,'node_modules/@mostorm/axiom-mcp/dist/server.js');
  const client=new Client({name:'w14-ts-version',version:'1'});
  try {
    await client.connect(new StdioClientTransport({command:process.execPath,args:[server,'--directory',out,'--target',target,'--output',output],
      env:{PATH:process.env.PATH,HOME:home,TMPDIR:out,LANG:'C.UTF-8'},stderr:'pipe'}));
    const call=async(name,args={})=>{const r=await client.callTool({name,arguments:args});assert(!r.isError,JSON.stringify(r));return JSON.parse(r.content[0].text);};
    const tools=(await client.listTools()).tools.map(x=>x.name);assert(tools.includes('open_board')&&tools.includes('save_as'));
    const opened=await call('open_board');assert.deepEqual(opened.scene,scene);
    const before=structuredClone(scene.objects[0]),after=structuredClone(before);after.transform[4]+=1;
    const changed=await call('patch_board',{revision:opened.revision,changes:[{action:'update',before,after}]});
    scene=structuredClone(scene);scene.objects[0]=after;assert.deepEqual((await call('query_draft')).scene,scene);
    await call('save_as',{revision:changed.revision});
    const actual=await readFile(path.join(out,output));assert.deepEqual(JSON.parse(actual),scene);
    return {label,sha256:hash(actual)};
  }finally{await client.close();}
}
const a=await phase('old',old,'source.axiom.json','old.axiom.json');
const b=await phase('new',next,'old.axiom.json','new.axiom.json');
const c=await phase('rollback',old,'new.axiom.json','rollback.axiom.json');
assert.equal(hash(await readFile(path.join(out,'source.axiom.json'))),hash(source));
assert.equal(await readFile(path.join(out,'sentinel.txt'),'utf8'),'unchanged');
console.log(JSON.stringify({phases:[a,b,c],sourceSha256:hash(source),sentinelPreserved:true,scope:'installed TS Scene drafts only; no Web WASM, real project or Live'},null,2));
