import test from 'node:test';
import assert from 'node:assert/strict';
import {mkdir,mkdtemp,realpath,rm,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import WebSocket from 'ws';
import {startManagedWeb} from '../headless/managed-web.mjs';

const sdk=process.env.AXIOM_W6_WEB_SDK;
const delay=ms=>new Promise(r=>setTimeout(r,ms));
const gate=()=>{let release;const promise=new Promise(r=>{release=r;});return {promise,release};};
async function connect(url) {
  const ws=new WebSocket(url.replace('http:','ws:')+'session',{origin:new URL(url).origin}),queue=[];
  ws.on('message',b=>queue.push(JSON.parse(b.toString())));await new Promise((r,j)=>{ws.once('open',r);ws.once('error',j);});
  return {ws,send:m=>ws.send(JSON.stringify(m)),async take(fn){for(let i=0;i<400;i++){const index=queue.findIndex(fn);if(index>=0)return queue.splice(index,1)[0];await delay(10);}throw Error('message timeout');}};
}

test('managed Web rejects a build-only engine layout before opening a session',async t=>{
  const root=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-web-layout-')));
  t.after(()=>rm(root,{recursive:true,force:true}));
  await mkdir(path.join(root,'internal'));
  for(const asset of ['axiom.mjs','internal/axiom.mjs','internal/axiom.wasm']) {
    await writeFile(path.join(root,asset),'');
  }
  const owner={controller:{readBuildInfo:()=>assert.fail('incomplete SDK reached the owner')}};
  const start=()=>startManagedWeb({owner,sdkDirectory:root,run:fn=>fn(),stopAgent:()=>{}});
  await assert.rejects(start,{code:'ENOENT',path:path.join(root,'axiom.wasm')});
  await mkdir(path.join(root,'axiom.wasm'));
  await assert.rejects(start,/INVALID_CONFIG/);
});

test('a disconnected in-flight managed save is fenced and never replayed', {skip:!sdk&&'set AXIOM_W6_WEB_SDK',timeout:30000},async()=>{
  const blocked=gate(),entered=gate(),build={sdkVersion:'2.9.0.0',apiVersion:1,sourceRevision:'test-revision',dirty:false};
  const current={managedId:'11111111111111111111111111111111',documentId:'22222222222222222222222222222222',version:'7',sha256:'sha256:'+'a'.repeat(64),lease:'b'.repeat(64),path:'/private/host-only'};
  let authorized=true,writes=0,tail=Promise.resolve();
  const owner={mode:'headless',controller:{readBuildInfo:async()=>build},
    managedLease(){if(!authorized || this.mode!=='headless')throw Error('OWNER_UNAVAILABLE');return {...current};},
    async readManaged(){return new Uint8Array([1]);},
    async giveToBrowser(stop){authorized=false;stop();this.mode='browser';return {test:'checkpoint'};},
    get nextRevision(){return '8';},
    async takeFromBrowser(close){assert.equal(this.mode,'browser');await close('8');this.mode='headless';},
    authorize(){authorized=true;},revoke(){authorized=false;},
    async saveManaged(){writes++;entered.release();await blocked.promise;this.mode='blocked';return {...current,version:'8',sha256:'sha256:'+'c'.repeat(64)};},
    async readManagedForRecovery(){return {bytes:new Uint8Array([1]),managed:{...current,lease:undefined}};},
  };
  const run=fn=>{const result=tail.then(fn);tail=result.catch(()=>{});return result;};
  let bridge,client,duplicate;
  try {
    bridge=await startManagedWeb({owner,sdkDirectory:await realpath(sdk),run,stopAgent:()=>{}});
    client=await connect(bridge.url);client.send({id:1,action:'pair'});const code=(await client.take(m=>m.event==='pairing')).code;
    await bridge.approve({code,managedId:current.managedId,documentId:current.documentId,permissions:['read','write'],ttlSeconds:60});
    const approved=await client.take(m=>m.event==='approved'),managed=approved.managed;
    assert(!Object.hasOwn(managed,'lease'));assert(!JSON.stringify(approved).includes(current.lease));assert(!JSON.stringify(approved).includes(current.path));
    client.send({id:2,action:'open',expected:managed,build});const opened=await client.take(m=>m.id===2);
    assert.equal(opened.result.mode,'edit');assert(!JSON.stringify(opened).includes(current.lease));assert(!JSON.stringify(opened).includes(current.path));
    client.send({id:3,action:'save',expected:managed,checkpoint:{documentId:current.documentId,restore:{documentRevision:'8'}}});
    await entered.promise;assert.equal(writes,1);client.ws.terminate();
    for(let i=0;i<100&&!bridge.recoveryRequired;i++)await delay(10);assert.equal(bridge.recoveryRequired,true);
    blocked.release();await tail;assert.equal(writes,1);assert.equal(authorized,false);
    await delay(50);assert.equal(writes,1);
    duplicate=await connect(bridge.url);duplicate.send({id:1,action:'pair'});await duplicate.take(m=>m.event==='pairing');
    const duplicateClosed=new Promise(resolve=>duplicate.ws.once('close',resolve));duplicate.send({id:1,action:'pair'});
    await Promise.race([duplicateClosed,delay(5000).then(()=>{throw Error('duplicate request remained connected');})]);
    assert.equal(writes,1);
  } finally {blocked.release();duplicate?.ws.terminate();client?.ws.terminate();await bridge?.close();}
});
