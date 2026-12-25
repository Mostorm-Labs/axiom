import {test} from 'node:test';
import assert from 'node:assert/strict';
import {execFile,spawn} from 'node:child_process';
import {promisify} from 'node:util';
import {createInterface} from 'node:readline';
import {randomBytes} from 'node:crypto';
import {copyFile,mkdtemp,readFile,realpath,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import WebSocket from 'ws';
import {createLiveAgent} from '../../axiom-live/index.mjs';
import {createHeadlessHost} from '../../../sdk/native/node/controller.mjs';
import {openProjectBundle} from '../../../sdk/native/node/project-bundle.mjs';
import {createExclusiveOwner} from '../headless/owner.mjs';

const sdk=process.env.AXIOM_W6_NATIVE_SDK,sample=process.env.AXIOM_W6_PROJECT_SAMPLE,binary=process.env.AXIOM_W6_CLI;
const delay=ms=>new Promise(r=>setTimeout(r,ms));
test('C++ CLI MCP edits a full project through the exclusive Headless owner', {skip:(!sdk||!sample||!binary)&&'set W6 Native SDK, project sample and CLI',timeout:180000},async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-cli-'))),library=path.join(sdk,'lib/axiom.framework/axiom');
  const token=randomBytes(32).toString('hex'),origin='http://127.0.0.1:54321',id='bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbc';
  let host,owner,review,reviewHost,agent,child;
  try {
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId:'481914a27d4e4ea882028dd146bd0123'});
    await owner.openProject(new Uint8Array(await readFile(sample)),async entry=>entry.resourceId==='0202fc00000000000000000000000000'
      ?new Uint8Array(await readFile(new URL('../../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url))):undefined);
    owner.authorize();
    const initial=await owner.importManaged();
    child=spawn(binary,['mcp','--live-port','0','--live-origin',origin],{env:{...process.env,AXIOM_LIVE_TOKEN:token},stdio:['pipe','pipe','pipe']});
    let stderr='';const portPromise=new Promise((resolve,reject)=>{child.stderr.on('data',b=>{stderr+=b.toString();const m=stderr.match(/listening on 127\.0\.0\.1:(\d+)/);if(m)resolve(+m[1]);});child.once('exit',()=>reject(Error('CLI exited before readiness')));});
    const pending=new Map();let sequence=0;createInterface({input:child.stdout}).on('line',line=>{const msg=JSON.parse(line),p=pending.get(msg.id);if(p){pending.delete(msg.id);clearTimeout(p.timer);msg.error?p.reject(Error(JSON.stringify(msg.error))):p.resolve(msg.result);}});
    const rpc=(method,params={})=>new Promise((resolve,reject)=>{const id=++sequence,timer=setTimeout(()=>reject(Error('CLI timeout')),60000);pending.set(id,{resolve,reject,timer});child.stdin.write(JSON.stringify({jsonrpc:'2.0',id,method,params})+'\n');});
    const call=(name,args={})=>rpc('tools/call',{name,arguments:args});
    const value=r=>{assert(!r.isError,JSON.stringify(r));return JSON.parse(r.content.find(c=>c.type==='text').text);};
    const port=await portPromise;await rpc('initialize',{protocolVersion:'2025-06-18',capabilities:{},clientInfo:{name:'w6-cli',version:'1'}});
    child.stdin.write(JSON.stringify({jsonrpc:'2.0',method:'notifications/initialized'})+'\n');
    class OriginSocket extends WebSocket {constructor(url){super(url,{origin});}}
    agent=createLiveAgent({controller:owner.controller,sessionId:'w6',canvasId:'full',WebSocket:OriginSocket,reconnectDelay:100});
    agent.start({url:`ws://127.0.0.1:${port}/`,token});
    for(let n=0;n<400&&!agent.target;n++)await delay(25);const target=agent.target;assert(target);
    assert((await call('live_read',{target})).isError);
    const basis=value(await call('live_project_basis',{target})).basis;
    const shape={objectId:id,kind:'rectangle',bounds:{x:12,y:16,width:30,height:20}};
    assert.equal(value(await call('live_project_create_shape',{target,basis,shape})).objectId,id);
    assert((await call('live_project_create_shape',{target,basis,shape})).isError);
    const next=value(await call('live_project_basis',{target})),imageId=next.index.objects.find(o=>o.kind==='image').objectId;
    assert.equal(value(await call('live_project_transform',{target,basis:next.basis,transform:{objectIds:[imageId],matrix:[1,0,0,1,12,0]}})).changed,true);
    const managed=value(await call('live_managed_info',{target}));assert(!Object.hasOwn(managed,'lease'));assert.equal(managed.managedId,initial.managedId);
    const saveBasis=value(await call('live_project_basis',{target})).basis;
    const savedInfo=value(await call('live_managed_save',{target,basis:saveBasis,managed}));assert.notEqual(savedInfo.sha256,initial.sha256);
    assert((await call('live_managed_save',{target,basis:saveBasis,managed})).isError);
    const saved=await owner.readManaged(owner.managedLease());agent.stop();await owner.close();owner=host=undefined;
    reviewHost=await createHeadlessHost({library});review=(await openProjectBundle(reviewHost,saved)).controller;
    assert.equal((await review.readState()).objects,3);assert.equal((await review.readShape(id)).id,id);
    assert.equal((await review.queryObjects()).objects.find(o=>o.objectId===imageId).transform[4],321);
    assert.equal((await review.resources.list()).entries.length,3);
  } finally {
    agent?.stop();if(review)await review.close();if(reviewHost)await reviewHost.close().catch(()=>{});if(owner)await owner.close();else if(host)await host.close();
    if(child){child.stdin.end();await Promise.race([new Promise(resolve=>child.once('exit',resolve)),delay(5000).then(()=>child.kill())]);}
    await rm(directory,{recursive:true,force:true});
  }
});

test('C++ project CLI inspects, edits and saves a protected AXMB copy', {skip:(!sdk||!sample||!binary)&&'set W6 Native SDK, project sample and CLI',timeout:180000},async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-cli-files-'))),library=path.join(sdk,'lib/axiom.framework/axiom');
  const helper=fileURLToPath(new URL('../../../tools/axiom-cli/project.mjs',import.meta.url));
  const resource=fileURLToPath(new URL('../../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url));
  const run=promisify(execFile),env={...process.env,AXIOM_CLI_PROJECT_HELPER:helper},base=['--directory',directory,'--input','source.axiom','--library',library,'--resource',resource];
  let host,controller;
  try {
    await copyFile(sample,path.join(directory,'source.axiom'));const original=await readFile(path.join(directory,'source.axiom'));
    const read=JSON.parse((await run(binary,['project','inspect',...base],{env})).stdout);
    assert.equal(read.index.objects.length,2);assert.equal(read.resources.length,3);
    const shape={objectId:'cccccccccccccccccccccccccccccccd',kind:'rectangle',bounds:{x:45,y:50,width:35,height:25}};
    const changed=JSON.parse((await run(binary,['project','add-shape',...base,'--shape',JSON.stringify(shape),'--output','copy.axiom'],{env})).stdout);
    assert.equal(changed.result.objectId,shape.objectId);
    await assert.rejects(run(binary,['project','add-shape',...base,'--shape',JSON.stringify(shape),'--output','source.axiom'],{env}),error=>/PROJECT_FILE_EXISTS/.test(error.stderr));
    assert.deepEqual(await readFile(path.join(directory,'source.axiom')),original);
    host=await createHeadlessHost({library});controller=(await openProjectBundle(host,new Uint8Array(await readFile(path.join(directory,'copy.axiom'))))).controller;
    assert.equal((await controller.readState()).objects,3);assert.equal((await controller.readShape(shape.objectId)).id,shape.objectId);
    assert.equal((await controller.resources.list()).entries.length,3);
  } finally {if(controller)await controller.close();if(host)await host.close().catch(()=>{});await rm(directory,{recursive:true,force:true});}
});
