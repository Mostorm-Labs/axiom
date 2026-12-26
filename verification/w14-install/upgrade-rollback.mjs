// Old and new installed W5 hosts use the same exclusive synthetic store. No
// mutation is retried; failures retain the store for explicit inspection.
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createHash,randomBytes} from 'node:crypto';
import {copyFile,mkdir as posixMkdir,readFile,realpath,writeFile} from 'node:fs/promises';
import path from 'node:path';
import {createInterface} from 'node:readline';
import {pathToFileURL} from 'node:url';
const [oldConsumerArg,oldSdkArg,newConsumerArg,newSdkArg,fixtureArg,outputArg,documentArg,resourceMode]=process.argv.slice(2);
const win=process.platform==='win32' ? await import('./windows-host.mjs') : null;
const mkdir=win?.privateDirectory??posixMkdir;
if(!outputArg)throw Error('usage: upgrade-rollback.mjs OLD_CONSUMER OLD_SDK NEW_CONSUMER NEW_SDK FIXTURE NEW_OUTPUT [DOCUMENT_ID] [none]');
const oldConsumer=await realpath(oldConsumerArg),oldSdk=await realpath(oldSdkArg),newConsumer=await realpath(newConsumerArg),newSdk=await realpath(newSdkArg),fixture=await realpath(fixtureArg),out=path.resolve(outputArg);
await mkdir(out,{mode:0o700});const store=path.join(out,'store'),projects=path.join(out,'projects'),home=path.join(out,'home');
for(const dir of [store,projects,home])await mkdir(dir,{mode:0o700});
await copyFile(fixture,path.join(projects,'source.axiom'));
await writeFile(path.join(projects,'sentinel.txt'),'unchanged',{flag:'wx'});
const hash=b=>createHash('sha256').update(b).digest('hex'),sourceHash=hash(await readFile(path.join(projects,'source.axiom')));
const token=()=>randomBytes(32).toString('hex'),documentId=documentArg??'481914a27d4e4ea882028dd146bd0123';
const moduleRoot=path.join(newConsumer,'node_modules/@modelcontextprotocol/sdk/dist/esm/client');
const {Client}=await import(pathToFileURL(path.join(moduleRoot,'index.js')));
const {StreamableHTTPClientTransport}=await import(pathToFileURL(path.join(moduleRoot,'streamableHttp.js')));
const env={PATH:process.env.PATH,HOME:home,TMPDIR:out,LANG:'C.UTF-8'};
function service(consumer,sdk){
  const host=path.join(consumer,'node_modules/@mostorm/axiom-headless-local/bin/axiom-headless.mjs');
  const child=spawn(process.execPath,[host],{cwd:out,env:win?.hostEnvironment(sdk,home)??env,stdio:['pipe','pipe','pipe']}),pending=new Map();let id=0,stderr='';
  child.stderr.on('data',x=>stderr=(stderr+x.toString()).slice(-1000));
  const exited=new Promise(resolve=>child.once('exit',(code,signal)=>resolve({code,signal})));
  createInterface({input:child.stdout}).on('line',line=>{const m=JSON.parse(line),p=pending.get(m.id);if(p){pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error)):p.resolve(m.result);}});
  const send=(action,fields={})=>new Promise((resolve,reject)=>{const n=++id,timer=setTimeout(()=>{pending.delete(n);reject(Error('SERVICE_TIMEOUT '+stderr));},60000);pending.set(n,{resolve,reject,timer});child.stdin.write(JSON.stringify({id:n,action,...fields})+'\n');});
  return {child,send,exited};
}
let phase='initial',lastPublic;
async function run(label,consumer,sdk,shapeId,input) {
  phase=label;const daemon=service(consumer,sdk);let client,stopped=false;
  const board={sessionId:'upgrade',canvasId:'canvas',permissions:['read','write']},clientToken=token();
  const config={directory:store,projectDirectory:projects,library:path.join(sdk,win?'bin/axiom.dll':'lib/axiom.framework/axiom'),documentId,
    origin:'http://127.0.0.1:43219',board,browserToken:token(),peerId:'upgrade-host',clients:[{token:clientToken,targets:[board]}],autoAuthorize:true};
  try {
    const start=await daemon.send('start',{config});
    if(input){
      const resources=[];
      if(resourceMode!=='none') {
        const font=await readFile(path.join(consumer,'node_modules/@mostorm/axiom-headless-local/assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf'));
        resources.push({sha256:'sha256:'+hash(font),bytes:font.toString('base64')});
      }
      await daemon.send('openProjectFile',{name:'source.axiom',resources,authorize:true});
      await daemon.send('importManaged');
    }
    let target;for(let i=0;i<400;i++){const s=await daemon.send('status');if(s.agent==='connected'){target=s.target;break;}await new Promise(r=>setTimeout(r,25));}assert(target);
    client=new Client({name:'w14-version-drill',version:'1'});await client.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${start.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}}));
    const names=(await client.listTools()).tools.map(x=>x.name);assert(names.includes('live_project_create_shape')&&names.includes('live_managed_save'));
    const call=async(name,args)=>{const r=await client.callTool({name,arguments:args});assert(!r.isError,JSON.stringify(r));return JSON.parse(r.content.find(x=>x.type==='text').text);};
    const prior=await call('live_managed_info',{target});
    if(lastPublic)assert.deepEqual(prior,lastPublic);
    let view=await call('live_project_basis',{target});const before=view.index?.objects?.length??view.visibleIndex?.objects?.length;
    assert(Number.isInteger(before));
    const created=await call('live_project_create_shape',{target,basis:view.basis,shape:{objectId:shapeId,kind:'rectangle',bounds:{x:40+before*25,y:40,width:20,height:20}}});assert.equal(created.objectId,shapeId);
    view=await call('live_project_basis',{target});
    const after=view.index?.objects?.length??view.visibleIndex?.objects?.length;assert.equal(after,before+1);
    const saved=await call('live_managed_save',{target,basis:view.basis,managed:prior});assert(saved.sha256);
    lastPublic=await call('live_managed_info',{target});assert.equal(lastPublic.sha256,saved.sha256);
    const name=label+'.axiom',published=await daemon.send('saveProjectAs',{name});assert.equal(published.status,'saved');
    const bytes=await readFile(path.join(projects,name));assert.equal(bytes.subarray(0,4).toString(),'AXMB');assert.equal(hash(bytes),published.sha256);
    await client.close();client=undefined;await daemon.send('stop');assert.equal((await daemon.exited).code,0);stopped=true;
    return {label,before,after,outputSha256:hash(bytes),managedSha256:lastPublic.sha256,managedVersion:lastPublic.version};
  } finally {
    if(client)await client.close().catch(()=>{});
    if(!stopped&&daemon.child.exitCode===null){try{await daemon.send('stop');}catch{daemon.child.kill();}await daemon.exited;}
  }
}
try {
  const a=await run('old',oldConsumer,oldSdk,'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab',true);
  const b=await run('new',newConsumer,newSdk,'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbc',false);
  const c=await run('rollback',oldConsumer,oldSdk,'cccccccccccccccccccccccccccccccd',false);
  assert.equal(hash(await readFile(path.join(projects,'source.axiom'))),sourceHash);
  assert.equal(await readFile(path.join(projects,'sentinel.txt'),'utf8'),'unchanged');
  assert.equal(hash(await readFile(path.join(projects,'old.axiom'))),a.outputSha256);
  assert.equal(hash(await readFile(path.join(projects,'new.axiom'))),b.outputSha256);
  console.log(JSON.stringify({phases:[a,b,c],sourceHash,sentinelPreserved:true,scope:win?
    'adapted historical Windows host, current host, adapted historical host. Original rollback unqualified':
    'local old-source repack, new candidate, old-source repack; no published old host package'},null,2));
}catch(error){console.error(JSON.stringify({phase,error:String(error),storePreserved:store,sourceHash}));process.exitCode=1;}
