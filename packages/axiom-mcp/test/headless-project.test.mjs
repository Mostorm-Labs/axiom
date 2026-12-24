import {test} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {randomBytes,createHash} from 'node:crypto';
import {mkdir,mkdtemp,readFile,realpath,rm,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {decodeProjectBundle,openProjectBundle} from '../../../sdk/native/node/project-bundle.mjs';
import {createHeadlessHost} from '../../../sdk/native/node/controller.mjs';

const sdk=process.env.AXIOM_W6_NATIVE_SDK,sample=process.env.AXIOM_W6_PROJECT_SAMPLE;
const hash=b=>createHash('sha256').update(b).digest('hex');
function service() {
  const child=spawn(process.execPath,[fileURLToPath(new URL('../headless/service.mjs',import.meta.url))],{stdio:['pipe','pipe','pipe']});
  const exited=new Promise(resolve=>child.once('exit',(code,signal)=>resolve({code,signal})));
  const pending=new Map();let next=0;createInterface({input:child.stdout}).on('line',line=>{const m=JSON.parse(line),p=pending.get(m.id);if(!p)return;pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error)):p.resolve(m.result);});
  const send=(action,fields={})=>new Promise((resolve,reject)=>{const id=++next,timer=setTimeout(()=>reject(Error('service timeout')),60000);pending.set(id,{resolve,reject,timer});child.stdin.write(JSON.stringify({id,action,...fields})+'\n');});
  return {child,exited,send};
}
test('authorized MCP renders imported project; service restart exports complete bundle', {skip:(!sdk||!sample)&&'set W6 native SDK and project sample',timeout:180000},async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-service-')));
  const source=await readFile(sample), font=await readFile(new URL('../../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url));
  const projectDirectory=path.join(directory,'projects');await mkdir(projectDirectory);await writeFile(path.join(projectDirectory,'源.axiom'),source);
  const token=()=>randomBytes(32).toString('hex'),board={sessionId:'w6-s',canvasId:'w6-c',permissions:['read','write']};
  const clientToken=token(),peerToken=token(),readToken=token(),config={directory,library:path.join(sdk,'lib/axiom.framework/axiom'),documentId:'481914a27d4e4ea882028dd146bd0123',
    origin:'http://127.0.0.1:43219',board,browserToken:token(),peerId:'w6-peer',clients:[{token:clientToken,targets:[board]},{token:peerToken,targets:[board]},{token:readToken,targets:[{...board,permissions:['read']}]}],autoAuthorize:true,projectDirectory};
  let one,two,client,peer,readonly,host,controller;
  try {
    one=service();const start=await one.send('start',{config});
    await assert.rejects(one.send('openProject',{project:'invalid!',resources:[]}),/INVALID_REQUEST/);
    const opened=await one.send('openProjectFile',{name:'源.axiom',resources:[{sha256:'sha256:'+hash(font),bytes:font.toString('base64')}],authorize:true});
    assert.equal(opened.sourceSha256,hash(source));
    let target;for(let n=0;n<400;n++){const status=await one.send('status');if(status.agent==='connected'){target=status.target;break;}await new Promise(r=>setTimeout(r,25));}assert(target);
    client=new Client({name:'w6-project-test',version:'1'});
    await client.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${start.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}}));
    const image=await client.callTool({name:'live_screenshot',arguments:{target}});assert.equal(image.content[0].mimeType,'image/png');
    const scene=await client.callTool({name:'live_read',arguments:{target}});assert.equal(scene.isError,true);
    const basisResult=await client.callTool({name:'live_project_basis',arguments:{target}});assert(!basisResult.isError);
    const summary=JSON.parse(basisResult.content[0].text),basis=summary.basis,shape={objectId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab',kind:'rectangle',bounds:{x:40,y:40,width:30,height:20}};
    assert.equal(summary.index.objects.length,2);assert(summary.index.objects.some(o=>o.kind==='image'));
    assert.equal(summary.resources.entries.length,3);assert(summary.resources.entries.some(e=>e.kind===1));assert(summary.resources.entries.some(e=>e.kind===2));
    assert(summary.resources.entries.every(e=>!Object.hasOwn(e,'token')));
    const connect=async credential=>{const c=new Client({name:'w6-peer-test',version:'1'});await c.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${start.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${credential}`}}}));return c;};
    peer=await connect(peerToken);readonly=await connect(readToken);
    assert((await peer.callTool({name:'live_project_create_shape',arguments:{target,basis,shape}})).isError);
    assert((await readonly.callTool({name:'live_project_create_shape',arguments:{target,basis,shape}})).isError);
    const created=await client.callTool({name:'live_project_create_shape',arguments:{target,basis,shape}});assert(!created.isError,JSON.stringify(created));
    assert.equal(JSON.parse(created.content[0].text).objectId,shape.objectId);
    assert((await client.callTool({name:'live_project_create_shape',arguments:{target,basis,shape}})).isError);
    const next=JSON.parse((await client.callTool({name:'live_project_basis',arguments:{target}})).content[0].text);
    const imageId=next.index.objects.find(o=>o.kind==='image').objectId;
    const moved=await client.callTool({name:'live_project_transform',arguments:{target,basis:next.basis,transform:{objectIds:[imageId],matrix:[1,0,0,1,12,0]}}});
    assert(!moved.isError,JSON.stringify(moved));assert.equal(JSON.parse(moved.content[0].text).changed,true);
    await peer.close();peer=undefined;await readonly.close();readonly=undefined;
    await client.close();client=undefined;await one.send('stop');assert.equal((await one.exited).code,0);one=undefined;
    two=service();await two.send('start',{config});
    await assert.rejects(two.send('saveProjectAs',{name:'源.axiom'}),/PROJECT_FILE_EXISTS/);
    const saved=await two.send('saveProjectAs',{name:'copy.axiom'});assert.equal(saved.status,'saved');
    const decoded=await decodeProjectBundle(new Uint8Array(await readFile(path.join(projectDirectory,'copy.axiom'))));
    assert.equal(decoded.manifest.documentId,config.documentId);assert.equal(decoded.blobs.size,3);assert.equal(hash(await readFile(path.join(projectDirectory,'源.axiom'))),hash(source));
    await two.send('stop');assert.equal((await two.exited).code,0);two=undefined;
    host=await createHeadlessHost({library:config.library});controller=(await openProjectBundle(host,new Uint8Array(await readFile(path.join(projectDirectory,'copy.axiom'))))).controller;
    assert.equal((await controller.readState()).objects,3);assert.equal((await controller.readShape(shape.objectId)).id,shape.objectId);
    assert.equal((await controller.queryObjects()).objects.find(o=>o.objectId===imageId).transform[4],321);
  } finally {if(controller)await controller.close();if(host)await host.close().catch(()=>{});for(const c of [client,peer,readonly])if(c)await c.close();for(const s of [one,two])if(s){try{await s.send('stop');}catch{s.child.kill();}await s.exited;}await rm(directory,{recursive:true,force:true});}
});
