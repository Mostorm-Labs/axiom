// Reopen the independent client's AXMB through the installed exclusive W5 host.
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createHash,randomBytes} from 'node:crypto';
import {mkdir,readFile,realpath} from 'node:fs/promises';
import path from 'node:path';
import {createInterface} from 'node:readline';
import {pathToFileURL} from 'node:url';

const [consumerArg,sdkArg,runArg,proofArg]=process.argv.slice(2);
const win=process.platform==='win32'?await import('./windows-host.mjs'):null;
if(win)assert(proofArg,'Windows requires a same-run proof');
if(!runArg)throw Error('usage: native-client-reopen.mjs CONSUMER SDK RUN [FRESH_SOURCE_PROOF]');
const consumer=await realpath(consumerArg),sdk=await realpath(sdkArg),run=await realpath(runArg);
const report=JSON.parse(await readFile(path.join(run,'client-2.log'),'utf8'));
if(proofArg) {
  const proof=JSON.parse(await readFile(proofArg,'utf8'));
  assert.equal(proof.sourceSha256,'65e2261dd6565641eaca58964f98724641e6dc97697469e5e1b93ef9fab44a6b');
  assert.equal(report.originalSha256,proof.inputSha256);assert.equal(report.documentId,proof.documentId);
  assert.equal(report.before.documentId,proof.documentId);assert.equal(report.after.documentId,proof.documentId);
  assert.deepEqual(report.objectsBefore.objects,proof.objects);
  assert.deepEqual(report.shapeBefore,proof.shapes['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab']);
  assert.equal(report.pngBeforeSha256,proof.pngSha256);assert.notEqual(report.pngSha256,proof.pngSha256);
  assert.deepEqual(report.blobHashes,proof.blobHashes);assert.equal(report.duplicateRejected,true);
  const normalize=items=>items.map(({resourceId,kind,revision,byteLength,sha256})=>({resourceId,kind,revision,byteLength,sha256})).sort((a,b)=>a.resourceId.localeCompare(b.resourceId));
  assert.deepEqual(normalize(report.resources.entries),proof.resources);
}
const modules=path.join(consumer,'node_modules'),host=path.join(modules,'@mostorm/axiom-headless-local/bin/axiom-headless.mjs');
const {Client}=await import(pathToFileURL(path.join(modules,'@modelcontextprotocol/sdk/dist/esm/client/index.js')));
const {StreamableHTTPClientTransport}=await import(pathToFileURL(path.join(modules,'@modelcontextprotocol/sdk/dist/esm/client/streamableHttp.js')));
const sha=b=>createHash('sha256').update(b).digest('hex'),token=()=>randomBytes(32).toString('hex');
const input=path.join(run,'projects/new.axiom'),output=path.join(run,'projects/independent.axiom');
assert.equal(sha(await readFile(input)),report.originalSha256);assert.equal(sha(await readFile(output)),report.projectSha256);
assert.equal(sha(await readFile(path.join(run,'projects/independent.png'))),report.pngSha256);
const store=path.join(run,'reopen-store');await (win?.privateDirectory??mkdir)(store,{mode:0o700});
const env=win?.hostEnvironment(sdk,path.join(run,'home'))??{PATH:process.env.PATH,HOME:path.join(run,'home'),TMPDIR:path.join(run,'tmp'),LANG:'C.UTF-8'};
const child=spawn(process.execPath,[host],{cwd:run,env,stdio:['pipe','pipe','pipe']});
const pending=new Map();let counter=0,stderr='',client,stopped=false;
child.stderr.on('data',x=>stderr=(stderr+x.toString()).slice(-2000));
const exited=new Promise(resolve=>child.once('exit',(code,signal)=>resolve({code,signal})));
createInterface({input:child.stdout}).on('line',line=>{const m=JSON.parse(line),p=pending.get(m.id);if(!p)return;
  pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error)):p.resolve(m.result);});
const send=(action,fields={})=>new Promise((resolve,reject)=>{const id=++counter,timer=setTimeout(()=>{pending.delete(id);reject(Error('SERVICE_TIMEOUT '+stderr));},60000);
  pending.set(id,{resolve,reject,timer});child.stdin.write(JSON.stringify({id,action,...fields})+'\n');});
try {
  const board={sessionId:'w14-native-client',canvasId:'canvas',permissions:win?['read']:['read','write']},clientToken=token();
  const config={directory:store,projectDirectory:path.join(run,'projects'),library:path.join(sdk,win?'bin/axiom.dll':'lib/axiom.framework/axiom'),
    documentId:report.documentId,origin:'http://127.0.0.1:43219',board,browserToken:token(),peerId:'w14-native-client',
    clients:[{token:clientToken,targets:[board]}]};
  const start=await send('start',{config});
  const opened=await send('openProjectFile',{name:'independent.axiom',resources:[],authorize:true});
  assert.equal(opened.sourceSha256,report.projectSha256);
  let target;for(let i=0;i<400;i++){const s=await send('status');if(s.agent==='connected'){target=s.target;break;}await new Promise(r=>setTimeout(r,25));}assert(target);
  client=new Client({name:'w14-reopen-verifier',version:'1'});
  await client.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${start.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}}));
  const call=async(name,args)=>{const r=await client.callTool({name,arguments:args});assert(!r.isError,JSON.stringify(r));return r;};
  const value=r=>JSON.parse(r.content.find(x=>x.type==='text').text);
  const basis=value(await call('live_project_basis',{target})),objects=value(await call('live_objects',{target}));
  assert.equal(basis.basis.documentId,report.documentId);
  const expected=report.objectsAfter.objects.map(({objectId,kind,transform})=>({objectId,kind,transform})).sort((a,b)=>a.objectId.localeCompare(b.objectId));
  const actual=objects.objects.map(({objectId,kind,transform})=>({objectId,kind,transform})).sort((a,b)=>a.objectId.localeCompare(b.objectId));
  assert.deepEqual(actual,expected);
  const fields=({resourceId,kind,revision,byteLength,sha256})=>({resourceId,kind,revision,byteLength,sha256});
  assert.deepEqual(basis.resources.entries.map(fields).sort((a,b)=>a.resourceId.localeCompare(b.resourceId)),
    report.resources.entries.map(fields).sort((a,b)=>a.resourceId.localeCompare(b.resourceId)));
  const image=await call('live_screenshot',{target}),png=Buffer.from(image.content.find(x=>x.type==='image').data,'base64');
  assert.equal(sha(png),report.pngSha256);
  await client.close();client=undefined;await send('stop');assert.deepEqual(await exited,{code:0,signal:null});stopped=true;
  assert.equal(sha(await readFile(input)),report.originalSha256);assert.equal(sha(await readFile(output)),report.projectSha256);
  console.log(JSON.stringify({documentId:report.documentId,projectSha256:report.projectSha256,originalSha256:report.originalSha256,
    pngSha256:sha(png),objects:actual,resources:basis.resources.entries.map(fields),scope:'installed W5 host reopen; independent Native client is not a product'}));
} finally {
  if(client)await client.close().catch(()=>{});
  if(!stopped&&child.exitCode===null){try{await send('stop');}catch{child.kill();}await exited;}
}
