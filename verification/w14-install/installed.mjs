// Exercise the installed host and SDK only; the synthetic output directory must
// not already exist. This is a two-process host test, not product UI evidence.
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createHash,randomBytes} from 'node:crypto';
import {mkdir as posixMkdir,readFile,realpath,writeFile} from 'node:fs/promises';
import path from 'node:path';
import {createInterface} from 'node:readline';
import {pathToFileURL} from 'node:url';

const [consumerArg,sdkArg,outputArg]=process.argv.slice(2);
const win=process.platform==='win32' ? await import('./windows-host.mjs') : null;
const mkdir=win?.privateDirectory??posixMkdir;
if(!consumerArg||!sdkArg||!outputArg)throw Error('usage: installed.mjs CONSUMER SDK NEW_OUTPUT');
const consumer=await realpath(consumerArg),sdk=await realpath(sdkArg),out=path.resolve(outputArg);
await mkdir(out,{mode:0o700});
const projects=path.join(out,'projects'),home=path.join(out,'home');
await mkdir(projects,{mode:0o700});await mkdir(home,{mode:0o700});
const modules=path.join(consumer,'node_modules'),host=path.join(modules,'@mostorm/axiom-headless-local/bin/axiom-headless.mjs');
const {Client}=await import(pathToFileURL(path.join(modules,'@modelcontextprotocol/sdk/dist/esm/client/index.js')));
const {StreamableHTTPClientTransport}=await import(pathToFileURL(path.join(modules,'@modelcontextprotocol/sdk/dist/esm/client/streamableHttp.js')));
const digest=x=>createHash('sha256').update(x).digest('hex'), token=()=>randomBytes(32).toString('hex');
const documentId='1234567890abcdef1234567890abcdef';
const env=win?.hostEnvironment(sdk,home)??{PATH:process.env.PATH,HOME:home,TMPDIR:out,LANG:'C.UTF-8'};

function service() {
  const child=spawn(process.execPath,[host],{cwd:out,env,stdio:['pipe','pipe','pipe']}),pending=new Map();
  let id=0,stderr='';child.stderr.on('data',x=>stderr+=x.toString());
  const exited=new Promise(resolve=>child.once('exit',(code,signal)=>resolve({code,signal})));
  createInterface({input:child.stdout}).on('line',line=>{
    const m=JSON.parse(line),p=pending.get(m.id);if(!p)return;
    pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error)):p.resolve(m.result);
  });
  const send=(action,fields={})=>new Promise((resolve,reject)=>{
    const n=++id,timer=setTimeout(()=>{pending.delete(n);reject(Error('service timeout: '+stderr.slice(-1000)));},60000);
    pending.set(n,{resolve,reject,timer});child.stdin.write(JSON.stringify({id:n,action,...fields})+'\n');
  });
  return {child,send,exited};
}

async function run(store,source) {
  await mkdir(store,{mode:0o700});const daemon=service();let client;
  const board={sessionId:'w14',canvasId:'canvas',permissions:['read','write']},clientToken=token();
  const config={directory:store,library:path.join(sdk,win?'bin/axiom.dll':'lib/axiom.framework/axiom'),documentId,
    origin:'http://127.0.0.1:43219',board,browserToken:token(),peerId:'w14',
    clients:[{token:clientToken,targets:[board]}],projectDirectory:projects};
  try {
    const start=await daemon.send('start',{config});
    if(source)await daemon.send('openProjectFile',{name:source,resources:[],authorize:true});
    else {
      await daemon.send('createProject',{authorize:true});
      await assert.rejects(daemon.send('createProject',{authorize:true}),/OWNER_UNAVAILABLE/);
    }
    if(!source)await daemon.send('importManaged');
    let target;
    for(let n=0;n<400;n++) {const status=await daemon.send('status');if(status.agent==='connected'){target=status.target;break;}await new Promise(r=>setTimeout(r,25));}
    assert(target,'agent did not connect');
    client=new Client({name:'w14-installed-consumer',version:'1'});
    await client.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${start.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}}));
    const names=(await client.listTools()).tools.map(x=>x.name);
    for(const name of ['live_project_basis','live_project_create_shape','live_screenshot','live_managed_save'])assert(names.includes(name));
    const call=async(name,args)=>{const result=await client.callTool({name,arguments:args});assert(!result.isError,JSON.stringify(result));return result;};
    const json=result=>JSON.parse(result.content.find(x=>x.type==='text').text);
    const before=json(await call('live_project_basis',{target}));
    const beforeImage=await call('live_screenshot',{target});
    const beforePng=Buffer.from(beforeImage.content.find(x=>x.type==='image').data,'base64');
    if(win) {
      const objects=before.index?.objects??before.visibleIndex?.objects;
      assert.equal(objects.length,source?1:0);
      if(source)assert.equal(digest(beforePng),first.pngSha256,'reopened rendering changed');
    }
    const objectId=source?'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbc':'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab';
    const created=json(await call('live_project_create_shape',{target,basis:before.basis,shape:{objectId,kind:'rectangle',bounds:{x:source?100:40,y:40,width:30,height:20}}}));
    assert.equal(created.objectId,objectId);
    const image=await call('live_screenshot',{target});const png=Buffer.from(image.content.find(x=>x.type==='image').data,'base64');
    assert.deepEqual([...png.subarray(0,8)],[137,80,78,71,13,10,26,10]);
    assert.notEqual(digest(png),digest(beforePng),'render did not reflect the edit');
    const imageName=source?'reopened.png':'created.png';await writeFile(path.join(out,imageName),png,{flag:'wx'});
    if(!source) {
      const managed=json(await call('live_managed_info',{target}));
      const basis=json(await call('live_project_basis',{target})).basis;
      const saved=json(await call('live_managed_save',{target,basis,managed}));
      assert(saved.sha256);
    }
    const name=source?'edited.axiom':'created.axiom';
    const saved=await daemon.send('saveProjectAs',{name});assert.equal(saved.status,'saved');
    const bytes=await readFile(path.join(projects,name));assert.equal(bytes.subarray(0,4).toString(),'AXMB');
    assert.equal(saved.sha256,digest(bytes));
    await assert.rejects(daemon.send('saveProjectAs',{name}),/PROJECT_FILE_EXISTS/);
    assert.equal(digest(await readFile(path.join(projects,name))),digest(bytes));
    await client.close();client=undefined;await daemon.send('stop');assert.equal((await daemon.exited).code,0);
    return {name,sha256:digest(bytes),pngSha256:digest(png),objectId};
  } finally {
    if(client)await client.close().catch(()=>{});
    if(daemon.child.exitCode===null){try{await daemon.send('stop');}catch{daemon.child.kill();}await daemon.exited;}
  }
}

await writeFile(path.join(projects,'sentinel.txt'),'unchanged',{flag:'wx'});
const first=await run(path.join(out,'store-one'));
const second=await run(path.join(out,'store-two'),first.name);
assert.equal(digest(await readFile(path.join(projects,first.name))),first.sha256);
assert.equal(await readFile(path.join(projects,'sentinel.txt'),'utf8'),'unchanged');
console.log(JSON.stringify({first,second,discovery:true,managedSave:true,noReplace:true,sentinelPreserved:true,
  scope:'installed host and two separate Runtime processes; not a product UI or upgrade/rollback'},null,2));
