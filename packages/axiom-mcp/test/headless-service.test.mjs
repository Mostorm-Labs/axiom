import {test} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {randomBytes} from 'node:crypto';
import {mkdtemp,realpath,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {createHeadlessHost,createHeadlessController} from '../../../sdk/native/node/controller.mjs';
import {captureCheckpoint} from '../../../sdk/native/node/checkpoint.mjs';
import {createExclusiveOwner} from '../headless/owner.mjs';

const sdk=process.env.AXIOM_W5_NATIVE_SDK, library=sdk && path.join(sdk,'lib/axiom.framework/axiom');
const documentId='1234567890abcdef1234567890abcdef',options={documentId,permission:'localSingleUser'};
const shape={id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,
  style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};
const result=r=>{if(r.isError)throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};
const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
function service() {
  const child=spawn(process.execPath,[fileURLToPath(new URL('../headless/service.mjs',import.meta.url))],{stdio:['pipe','pipe','pipe']});
  const exited=new Promise(resolve=>child.once('exit',(code,signal)=>resolve({code,signal})));
  const pending=new Map();let next=0,stderr='';child.stderr.on('data',chunk=>{stderr+=chunk.toString().slice(0,2048);});
  createInterface({input:child.stdout}).on('line',line=>{const value=JSON.parse(line),p=pending.get(value.id);if(!p)return;pending.delete(value.id);clearTimeout(p.timer);value.error?p.reject(Error(value.error)):p.resolve(value.result);});
  const send=(action,fields={})=>new Promise((resolve,reject)=>{const id=++next,timer=setTimeout(()=>{pending.delete(id);reject(Error('service timeout '+stderr));},15000);pending.set(id,{resolve,reject,timer});child.stdin.write(JSON.stringify({id,action,...fields})+'\n');});
  return {child,send,exited};
}

test('actual service process restart restores committed MCP writes', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK',timeout:30000}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-service-')));
  const board={sessionId:'service-s',canvasId:'service-c',permissions:['read','write']};
  const browserToken=randomBytes(32).toString('hex'),clientToken=randomBytes(32).toString('hex');
  const config={directory,library,documentId,origin:'http://127.0.0.1:43219',board,browserToken,peerId:'service-peer',clients:[{token:clientToken,targets:[board]}],autoAuthorize:true};
  let host,owner,browser,one,two,three,four,client;
  const connect=async port=>{const c=new Client({name:'w5-service-test',version:'1'});await c.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}}));return c;};
  const call=(name,args={})=>client.callTool({name,arguments:args});
  const ready=async s=>{for(let i=0;i<200;i++){const state=await s.send('status');if(state.agent==='connected')return state.target;await wait(25);}throw Error('agent did not connect');};
  try {
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});await owner.beginBrowser();
    browser=await createHeadlessController({library,options});
    await owner.takeFromBrowser(async revision=>{const c=await captureCheckpoint(browser,documentId,revision);await browser.close();browser=undefined;return c;});
    await owner.close();owner=host=undefined;
    one=service();const first=await one.send('start',{config});let target=await ready(one);client=await connect(first.port);
    let read=result(await call('live_read',{target}));assert.equal(result(await call('live_import',{target,basis:read.basis,scene:{version:1,objects:[shape]}})).status,'applied');
    await client.close();client=undefined;await one.send('stop');assert.equal((await one.exited).code,0);const firstPid=one.child.pid;one=undefined;
    two=service();const second=await two.send('start',{config});assert.notEqual(two.child.pid,firstPid);target=await ready(two);client=await connect(second.port);
    read=result(await call('live_read',{target}));assert.equal(read.scene.objects[0].id,shape.id);
    assert.equal((await call('live_screenshot',{target})).content[0].mimeType,'image/png');
    await two.send('revoke');assert((await call('live_read',{target})).isError);
    await client.close();client=undefined;await two.send('stop');assert.equal((await two.exited).code,0);two=undefined;
    three=service();const third=await three.send('start',{config});const revoked=await three.send('status');
    assert.equal(revoked.authorized,false);assert.equal(revoked.agent,'stopped');
    client=await connect(third.port);assert.deepEqual(result(await call('live_targets')),[]);
    await three.send('authorize');target=await ready(three);assert.equal(result(await call('live_read',{target})).scene.objects[0].id,shape.id);
    await client.close();client=undefined;await three.send('stop');await three.exited;three=undefined;
    host=await createHeadlessHost({library,directory});const pending=await host.readStore();pending.status='pending';await host.writeStore(pending);await host.close();host=undefined;
    four=service();await assert.rejects(four.send('start',{config}),/RECOVERY_REQUIRED/);assert.equal((await four.exited).code,1);four=undefined;
    host=await createHeadlessHost({library,directory});assert.equal((await host.readStore()).status,'pending');await host.close();host=undefined;
  } finally {
    if(client)await client.close();for(const s of [one,two,three,four])if(s){try{await s.send('stop');}catch{s.child.kill();}await s.exited;}
    if(browser)await browser.close();if(owner)await owner.close();else if(host)await host.close();
    await rm(directory,{recursive:true,force:true});
  }
});
