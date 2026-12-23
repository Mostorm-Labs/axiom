// Uses the Agent from the integrated checkout by default. An explicit path lets
// an isolated integration environment test a candidate without changing Git.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { access } from 'node:fs/promises';
import path from 'node:path';
import { pathToFileURL, fileURLToPath } from 'node:url';
import WebSocket from 'ws';
import { LiveRpcServer } from '../dist/live-rpc.js';

const defaultAgent = fileURLToPath(new URL('../../axiom-live/index.mjs', import.meta.url));
const agentPath = path.resolve(process.env.AXIOM_LIVE_AGENT_PATH ?? defaultAgent);
try { await access(agentPath); } catch { throw new Error('Integrated Agent missing: supply AXIOM_LIVE_AGENT_PATH or integrate packages/axiom-live'); }
const { createLiveAgent } = await import(pathToFileURL(agentPath).href);
const origin='http://localhost:5173', token='integration-test-credential-not-a-real-secret';
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
async function waitFor(predicate,label) { const deadline=Date.now()+3000; while(!predicate()) { if(Date.now()>deadline) throw new Error(`Timed out: ${label}`); await delay(5); } }
function gate() { let resolve; const promise=new Promise(r=>{resolve=r;}); return {promise,resolve}; }
function controller() {
  let generation=1, writeGate;
  const calls={reads:0,writes:0,committed:0};
  const basis=()=>({owner:'owner',documentId:'0123456789abcdef0123456789abcdef',target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:String(generation)});
  return {calls,basis,advance(){generation++;},blockWrite(value){writeGate=value;},
    async exportSceneJson(){calls.reads++;return {basis:basis(),generation:String(generation),scene:{version:1,objects:[]}};},
    async applyScenePatch(_changes,options){calls.writes++;if(options.basis.generation!==String(generation))throw Object.assign(new Error('stale'),{code:'STALE'});if(writeGate)await writeGate.promise;calls.committed++;generation++;return {status:'applied',basis:basis(),results:[]};},
    async importSceneJson(scene,options){return this.applyScenePatch(scene.objects,options);}};
}
async function setup() {
  const rpc=new LiveRpcServer(token,new Set([origin])); const port=await rpc.listen(0);
  const sockets=[],requests=[],responses=[];
  class Socket extends WebSocket {
    constructor(url){super(url,{origin});sockets.push(this);this.addEventListener('message',event=>{const m=JSON.parse(event.data);if(m.method)requests.push(m);});}
    send(data,...args){const m=JSON.parse(data.toString());if(!m.method)responses.push(m);return super.send(data,...args);}
  }
  const model=controller(),agent=createLiveAgent({controller:model,sessionId:'s',canvasId:'c',WebSocket:Socket,reconnectDelay:25});
  agent.start({url:`ws://127.0.0.1:${port}/`,token}); await waitFor(()=>agent.state==='connected','registration');
  return {rpc,agent,model,sockets,requests,responses,peer(){const t=agent.target;return rpc.peers.get(JSON.stringify([t.sessionId,t.canvasId]));},async close(){agent.stop();await rpc.close();}};
}

test('stale basis requires fresh read before another write',async()=>{
  const x=await setup();
  try {
    const target=x.agent.target,read=await x.rpc.call(target,'scene.read');x.model.advance();
    await assert.rejects(x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]}),/LIVE_WRITE_OUTCOME_UNKNOWN/);
    assert.equal(x.model.calls.writes,1);
    assert.throws(()=>x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    const fresh=await x.rpc.call(target,'scene.read');
    assert.throws(()=>x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]}),/LIVE_BASIS_MISMATCH_NOT_DISPATCHED/);
    assert.equal((await x.rpc.call(target,'scene.patch',{basis:fresh.basis,changes:[]})).status,'applied');
  } finally {await x.close();}
});

test('in-flight duplicate is not dispatched and revoke fences future calls',async()=>{
  const x=await setup(),blocked=gate();
  try {
    const target=x.agent.target,read=await x.rpc.call(target,'scene.read');x.model.blockWrite(blocked);
    const write=x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    const unknown=assert.rejects(write,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.model.calls.writes===1,'admitted write');
    assert.throws(()=>x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]}),/LIVE_BUSY_NOT_DISPATCHED/);
    x.rpc.revoke(target);await unknown;
    assert.throws(()=>x.rpc.call(target,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
    blocked.resolve();await waitFor(()=>x.model.calls.committed===1,'admitted write completed');await delay(75);
    assert.equal(x.model.calls.writes,1);assert.deepEqual(x.rpc.targets(),[]);
  } finally {blocked.resolve();await x.close();}
});

test('disconnect does not replay a write and reconnect requires a fresh read',async()=>{
  const x=await setup(),blocked=gate();
  try {
    const old=x.agent.target,read=await x.rpc.call(old,'scene.read');x.model.blockWrite(blocked);
    const write=x.rpc.call(old,'scene.patch',{basis:read.basis,changes:[]});
    const unknown=assert.rejects(write,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.model.calls.writes===1,'write admitted');x.sockets.at(-1).terminate();await unknown;
    await waitFor(()=>x.agent.state==='connected'&&x.agent.target.connectionId!==old.connectionId,'reconnection');
    assert.throws(()=>x.rpc.call(x.agent.target,'scene.patch',{basis:read.basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    blocked.resolve();await waitFor(()=>x.model.calls.committed===1,'admitted write completion');
    const fresh=await x.rpc.call(x.agent.target,'scene.read');assert.notDeepEqual(fresh.basis,read.basis);
    await delay(50);assert.equal(x.model.calls.writes,1);
  } finally {blocked.resolve();await x.close();}
});

test('Agent rejects a repeated request ID without repeating the write',async()=>{
  const x=await setup();
  try {
    const target=x.agent.target,read=await x.rpc.call(target,'scene.read');
    x.model.applyScenePatch=async()=>{x.model.calls.writes++;return {status:'applied'};};
    const peer=x.peer(),request={jsonrpc:'2.0',id:'duplicate',method:'scene.patch',params:{target,basis:read.basis,changes:[]}};
    peer.ws.send(JSON.stringify(request));peer.ws.send(JSON.stringify(request));
    peer.ws.send(JSON.stringify({jsonrpc:'2.0',id:'barrier',method:'scene.read',params:{target}}));
    await waitFor(()=>x.responses.some(r=>r.id==='barrier')||peer.ws.readyState!==WebSocket.OPEN,'duplicate processed');
    assert.ok(x.model.calls.writes<=1,'duplicate request repeated a write');
  } finally {await x.close();}
});

test('Agent requires a fresh read after structured stale partial failure',async()=>{
  const x=await setup();
  try {
    const target=x.agent.target,read=await x.rpc.call(target,'scene.read');
    x.model.applyScenePatch=async()=>{x.model.calls.writes++;return {status:'failed',basis:read.basis,results:[],failed:{index:0,id:'x',code:'STALE',outcome:'rejected'},remainingFrom:1};};
    const result=await x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});assert.equal(result.failed.code,'STALE');
    const peer=x.peer();peer.ws.send(JSON.stringify({jsonrpc:'2.0',id:'after-stale',method:'scene.patch',params:{target,basis:read.basis,changes:[]}}));
    await waitFor(()=>x.responses.some(r=>r.id==='after-stale')||peer.ws.readyState!==WebSocket.OPEN,'stale retry handled');
    assert.equal(x.model.calls.writes,1,'Agent sent stale retry to Controller without reading');
  } finally {await x.close();}
});

test('local Agent stop prevents queued work from reaching Controller',async()=>{
  const x=await setup(),blocked=gate();
  try {
    const target=x.agent.target,read=await x.rpc.call(target,'scene.read');x.model.blockWrite(blocked);
    const write=x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    const unknown=assert.rejects(write,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.model.calls.writes===1,'write admitted');
    const peer=x.peer();peer.ws.send(JSON.stringify({jsonrpc:'2.0',id:'queued',method:'scene.patch',params:{target,basis:read.basis,changes:[]}}));
    await waitFor(()=>x.requests.some(r=>r.id==='queued'),'queued delivered');x.agent.stop();blocked.resolve();await unknown;
    await waitFor(()=>x.model.calls.committed===1,'admitted write completion');await delay(50);
    assert.equal(x.model.calls.writes,1,'queued work ran after local revocation');
  } finally {blocked.resolve();await x.close();}
});
