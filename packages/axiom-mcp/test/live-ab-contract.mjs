// Integration test against B's exact committed Agent, fetched to an isolated
// temporary directory. AXIOM_LIVE_AGENT_PATH can override it for integration.
import { test, after } from 'node:test';
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtemp, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import WebSocket from 'ws';
import { LiveRpcServer } from '../dist/live-rpc.js';

const revision = '00e7fb2992026dabf82c762d71b3bf692dabc597';
const temp = await mkdtemp(path.join(tmpdir(), 'axiom-live-contract-'));
let agentPath = process.env.AXIOM_LIVE_AGENT_PATH;
if (!agentPath) {
  agentPath = path.join(temp, 'agent.mjs');
  const source = execFileSync('git', ['show', `${revision}:packages/axiom-live/index.mjs`]);
  await writeFile(agentPath, source);
}
const { createLiveAgent } = await import(pathToFileURL(path.resolve(agentPath)).href);
after(async () => { await rm(temp, {recursive:true, force:true}); });

const origin = 'http://localhost:5173';
const token = 'integration-test-credential-not-a-real-secret';
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));
async function waitFor(predicate, description) {
  const deadline = Date.now() + 3000;
  while (!predicate()) {
    if (Date.now() >= deadline) throw new Error(`Timed out: ${description}`);
    await delay(5);
  }
}
function gate() { let resolve; const promise = new Promise(r => { resolve = r; }); return {promise, resolve}; }
function controller() {
  let generation = 1, writeGate;
  const calls = {reads:0, writes:0, committed:0};
  const basis = () => ({owner:'owner',documentId:'0123456789abcdef0123456789abcdef',target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:String(generation)});
  return {
    calls, basis,
    advance() { generation++; },
    blockWrite(block) { writeGate = block; },
    async exportSceneJson() { calls.reads++; return {basis:basis(),generation:String(generation),scene:{version:1,objects:[]}}; },
    async applyScenePatch(_changes, options) {
      calls.writes++;
      if (options.basis.generation !== String(generation)) throw Object.assign(new Error('stale'),{code:'STALE'});
      if (writeGate) await writeGate.promise;
      calls.committed++; generation++;
      return {status:'applied',basis:basis(),generation:String(generation),results:[]};
    },
    async importSceneJson(scene, options) { return this.applyScenePatch(scene.objects, options); },
  };
}
async function setup({closeDelay = 0} = {}) {
  const rpc = new LiveRpcServer(token,new Set([origin]));
  const port = await rpc.listen(0);
  const sockets = [], requests = [], responses = [];
  class Socket extends WebSocket {
    constructor(url) {
      super(url,{origin}); sockets.push(this);
      this.addEventListener('message', event => {
        const message=JSON.parse(event.data);
        if (message.method) requests.push(message);
      });
    }
    set onclose(handler) {
      super.onclose = closeDelay ? event => setTimeout(() => handler.call(this,event),closeDelay) : handler;
    }
    get onclose() { return super.onclose; }
    send(data, ...args) {
      const message=JSON.parse(data.toString());
      if (!message.method) responses.push(message);
      return super.send(data,...args);
    }
  }
  const model = controller();
  const agent = createLiveAgent({controller:model,sessionId:'s',canvasId:'c',WebSocket:Socket,reconnectDelay:25});
  agent.start({url:`ws://127.0.0.1:${port}/`,token});
  await waitFor(() => agent.state === 'connected','agent registration');
  return {rpc, agent, model, sockets, requests, responses,
    async close() { agent.stop(); await rpc.close(); }};
}

test('stale basis is rejected, then fresh read permits a deliberate write',async()=>{
  const x=await setup();
  try {
    const target=x.agent.target, first=await x.rpc.call(target,'scene.read');
    x.model.advance();
    await assert.rejects(x.rpc.call(target,'scene.patch',{basis:first.basis,changes:[]}),/LIVE_WRITE_OUTCOME_UNKNOWN/);
    assert.equal(x.responses.at(-1).error.data.sdkCode,'STALE');
    assert.equal(x.model.calls.writes,1); assert.equal(x.model.calls.committed,0);
    await assert.rejects(x.rpc.call(target,'scene.patch',{basis:first.basis,changes:[]}),/LIVE_WRITE_OUTCOME_UNKNOWN/);
    assert.equal(x.responses.at(-1).error.message,'READ_REQUIRED');
    assert.equal(x.model.calls.writes,1);
    const fresh=await x.rpc.call(target,'scene.read');
    const result=await x.rpc.call(target,'scene.patch',{basis:fresh.basis,changes:[]});
    assert.equal(result.status,'applied'); assert.equal(x.model.calls.committed,1);
  } finally { await x.close(); }
});

test('disconnect during a write is unknown, never replayed, and requires fresh read',async()=>{
  const x=await setup(), blocked=gate();
  try {
    const old=x.agent.target, first=await x.rpc.call(old,'scene.read');
    x.model.blockWrite(blocked);
    const writing=x.rpc.call(old,'scene.patch',{basis:first.basis,changes:[]});
    const unknown=assert.rejects(writing,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.model.calls.writes===1,'first write admitted');
    x.sockets.at(-1).terminate(); await unknown;
    await waitFor(()=>x.agent.state==='connected' && x.agent.target.connectionId!==old.connectionId,'reconnected');
    assert.throws(()=>x.rpc.call(old,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
    const current=x.agent.target;
    const premature=x.rpc.call(current,'scene.patch',{basis:first.basis,changes:[]});
    const rejected=assert.rejects(premature,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    blocked.resolve(); await rejected;
    assert.equal(x.model.calls.writes,1); assert.equal(x.model.calls.committed,1);
    assert.equal(x.responses.at(-1).error.message,'READ_REQUIRED');
    const fresh=await x.rpc.call(current,'scene.read');
    assert.notDeepEqual(fresh.basis,first.basis);
    await delay(75); assert.equal(x.model.calls.writes,1);
    x.model.blockWrite(null);
    await x.rpc.call(current,'scene.patch',{basis:fresh.basis,changes:[]});
    assert.equal(x.model.calls.writes,2);
  } finally { blocked.resolve(); await x.close(); }
});

test('server revoke rejects in-flight calls, blocks reconnect, and prevents queued admission',async()=>{
  const x=await setup(), blocked=gate();
  try {
    const target=x.agent.target, read=await x.rpc.call(target,'scene.read');
    x.model.blockWrite(blocked);
    const first=x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    const firstUnknown=assert.rejects(first,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.model.calls.writes===1,'write admitted');
    const second=x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    const secondUnknown=assert.rejects(second,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.requests.filter(r=>r.method==='scene.patch').length===2,'second request queued');
    x.rpc.revoke(target); await Promise.all([firstUnknown,secondUnknown]);
    assert.throws(()=>x.rpc.call(target,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
    await waitFor(()=>x.agent.state!=='connected','Agent observes closed socket');
    blocked.resolve();
    await waitFor(()=>x.model.calls.committed===1,'admitted write completion');
    await waitFor(()=>x.sockets.length>=2,'reconnect attempted');
    await delay(75);
    assert.equal(x.model.calls.writes,1); assert.deepEqual(x.rpc.targets(),[]);
    assert.notEqual(x.agent.state,'connected');
  } finally { blocked.resolve(); await x.close(); }
});

test('server revoke can race queued work before the Agent observes closure',async()=>{
  const x=await setup({closeDelay:100}), blocked=gate();
  try {
    const target=x.agent.target, read=await x.rpc.call(target,'scene.read');
    x.model.blockWrite(blocked);
    const first=x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    const firstUnknown=assert.rejects(first,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.model.calls.writes===1,'write admitted');
    const second=x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    const secondUnknown=assert.rejects(second,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.requests.filter(r=>r.method==='scene.patch').length===2,'second request queued');
    x.rpc.revoke(target); blocked.resolve();
    await Promise.all([firstUnknown,secondUnknown]);
    await waitFor(()=>x.model.calls.writes===2,'queued request admitted before delayed close');
    assert.equal(x.model.calls.committed,1); // The simulated SDK rejects the second stale basis.
    assert.deepEqual(x.rpc.targets(),[]);
  } finally { blocked.resolve(); await x.close(); }
});

test('local Agent stop immediately fences queued work but cannot cancel an admitted write',async()=>{
  const x=await setup(), blocked=gate();
  try {
    const target=x.agent.target, read=await x.rpc.call(target,'scene.read');
    x.model.blockWrite(blocked);
    const first=x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    const firstUnknown=assert.rejects(first,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.model.calls.writes===1,'write admitted');
    const second=x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    const secondUnknown=assert.rejects(second,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await waitFor(()=>x.requests.filter(r=>r.method==='scene.patch').length===2,'second request queued');
    x.agent.stop(); blocked.resolve();
    await Promise.all([firstUnknown,secondUnknown]);
    await waitFor(()=>x.model.calls.committed===1,'admitted write completion');
    await delay(75);
    assert.equal(x.model.calls.writes,1); assert.equal(x.agent.state,'stopped');
    assert.deepEqual(x.rpc.targets(),[]);
  } finally { blocked.resolve(); await x.close(); }
});

test('a structured stale partial result does not itself force B to reread',async()=>{
  const x=await setup();
  try {
    const target=x.agent.target, read=await x.rpc.call(target,'scene.read');
    x.model.applyScenePatch=async()=>{
      x.model.calls.writes++;
      return {status:'failed',basis:read.basis,results:[],failed:{index:0,id:'x',code:'STALE',outcome:'rejected'},remainingFrom:1};
    };
    const result=await x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    assert.equal(result.failed.code,'STALE');
    await x.rpc.call(target,'scene.patch',{basis:read.basis,changes:[]});
    assert.equal(x.model.calls.writes,2); assert.equal(x.model.calls.reads,1);
  } finally { await x.close(); }
});

test('duplicate request IDs are not deduplicated by B and duplicate responses are ignored by A',async()=>{
  const x=await setup();
  try {
    const target=x.agent.target, read=await x.rpc.call(target,'scene.read');
    const realRequest=x.requests.at(-1);
    const ws=x.sockets.at(-1);
    // Re-send the already settled response: A must not match it to later work.
    ws.send(JSON.stringify({jsonrpc:'2.0',id:realRequest.id,result:{forged:true}}));
    const next=await x.rpc.call(target,'scene.read'); assert.ok(next.basis); assert.equal(next.forged,undefined);
    assert.notEqual(x.requests.at(-1).id,realRequest.id);
    // Inject a malformed sender that repeats an ID through the real server socket.
    // A's public call path generates a fresh UUID and does not issue these frames.
    const peer=x.rpc.peers.get(JSON.stringify([target.sessionId,target.canvasId]));
    const duplicate={jsonrpc:'2.0',id:'duplicate',method:'scene.patch',params:{target,basis:read.basis,changes:[]}};
    // Preserve the same basis to isolate duplicate-ID behavior from SDK fencing.
    x.model.applyScenePatch=async()=>{x.model.calls.writes++; return {status:'applied'};};
    peer.ws.send(JSON.stringify(duplicate)); peer.ws.send(JSON.stringify(duplicate));
    await waitFor(()=>x.responses.filter(r=>r.id==='duplicate').length===2,'duplicate responses');
    assert.equal(x.model.calls.writes,2);
  } finally { await x.close(); }
});
