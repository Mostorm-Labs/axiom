import { test } from 'node:test';
import assert from 'node:assert/strict';
import { once } from 'node:events';
import { createServer } from 'node:net';
import { fileURLToPath } from 'node:url';
import WebSocket from 'ws';
import { Client } from '@modelcontextprotocol/sdk/client/index.js';
import { StdioClientTransport } from '@modelcontextprotocol/sdk/client/stdio.js';
import { LiveRpcServer } from '../dist/live-rpc.js';

const token = 'test-credential-never-used-in-production';
const origin = 'http://localhost:5173';
const caps = ['scene.read','scene.import','scene.patch','scene.screenshot'];
async function connect(port: number, opts: {origin?: string; token?: string; generation?: string; sessionId?: string; canvasId?: string} = {}) {
  const ws = new WebSocket(`ws://127.0.0.1:${port}/`, {origin:opts.origin ?? origin});
  await once(ws,'open');
  const response = once(ws,'message');
  const sessionId=opts.sessionId ?? 's', canvasId=opts.canvasId ?? 'c';
  ws.send(JSON.stringify({jsonrpc:'2.0',id:'register',method:'session.register',params:{protocol:'axiom-live/1',token:opts.token ?? token,sessionId,canvasId,generation:opts.generation ?? 'g1',capabilities:caps}}));
  const [bytes]: any = await response;
  const result = JSON.parse(bytes.toString()).result;
  return {ws,target:{sessionId,canvasId,connectionId:result.connectionId}};
}
async function readPeer(rpc: LiveRpcServer, peer: Awaited<ReturnType<typeof connect>>, basis: any = {owner:'opaque'}) {
  const message=once(peer.ws,'message'); const read=rpc.call(peer.target,'scene.read');
  const [bytes]:any=await message; const request=JSON.parse(bytes.toString());
  peer.ws.send(JSON.stringify({jsonrpc:'2.0',id:request.id,result:{basis,scene:{version:1,objects:[]}}}));
  return await read;
}
test('multiple targets are isolated and reconnect supersedes an active generation',async()=>{
  const rpc=new LiveRpcServer(token,new Set([origin])); const port=await rpc.listen(0);
  try {
    const a=await connect(port); const other=await connect(port,{sessionId:'other',canvasId:'board'});
    assert.throws(()=>rpc.call({...a.target,sessionId:'other',canvasId:'board'},'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
    const {basis}=await readPeer(rpc,a);
    const sent=once(a.ws,'message'); const pending=rpc.call(a.target,'scene.import',{basis,scene:{}});
    const rejected=assert.rejects(pending,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await sent; const newer=await connect(port,{generation:'g2'});
    await rejected;
    assert.throws(()=>rpc.call(a.target,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
    assert.equal(rpc.targets().length,2);
    assert.ok(rpc.targets().some(t=>t.connectionId===other.target.connectionId));
    newer.ws.terminate(); other.ws.terminate();
  } finally { await rpc.close(); }
});
test('loopback authenticates, routes, fences reconnections and never replays writes',async()=>{
  const rpc = new LiveRpcServer(token,new Set([origin]));
  const port = await rpc.listen(0);
  try {
    const badOrigin = new WebSocket(`ws://127.0.0.1:${port}/`,{origin:'https://evil.invalid'});
    await assert.rejects(once(badOrigin,'open'));
    const bad = new WebSocket(`ws://127.0.0.1:${port}/`,{origin}); await once(bad,'open');
    bad.send(JSON.stringify({jsonrpc:'2.0',id:1,method:'session.register',params:{protocol:'axiom-live/1',token:'wrong',sessionId:'s',canvasId:'c',generation:'g',capabilities:caps}}));
    await once(bad,'close');
    const a=await connect(port); const first=once(a.ws,'message'); const read=rpc.call(a.target,'scene.read');
    const [request]:any=await first; const msg=JSON.parse(request.toString());
    assert.deepEqual(msg.params.target,a.target);
    a.ws.send(JSON.stringify({jsonrpc:'2.0',id:msg.id,result:{basis:{owner:'opaque',generation:'18446744073709551615'},scene:{version:1,objects:[]}}}));
    assert.equal((await read).basis.generation,'18446744073709551615');
    assert.throws(()=>rpc.call(a.target,'scene.patchAtomic',{basis:{},changes:[]}),/LIVE_CAPABILITY_UNSUPPORTED/);
    const inflight=once(a.ws,'message'); const write=rpc.call(a.target,'scene.patch',{basis:(await read).basis,changes:[]});
    await inflight; a.ws.terminate(); await assert.rejects(write,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    const b=await connect(port,{generation:'g2'}); assert.notEqual(a.target.connectionId,b.target.connectionId);
    assert.throws(()=>rpc.call(a.target,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
    assert.equal(b.ws.bufferedAmount,0); rpc.revoke(b.target);
    await once(b.ws,'close');
    const blocked=new WebSocket(`ws://127.0.0.1:${port}/`,{origin}); await once(blocked,'open');
    blocked.send(JSON.stringify({jsonrpc:'2.0',id:'r',method:'session.register',params:{protocol:'axiom-live/1',token,sessionId:'s',canvasId:'c',generation:'g3',capabilities:caps}}));
    await once(blocked,'close'); assert.deepEqual(rpc.targets(),[]);
  } finally { await rpc.close(); }
});

test('real stdio MCP routes to a simulated Agent and retains unknown write outcome',async()=>{
  const probe=createServer(); await new Promise<void>(resolve=>probe.listen(0,'127.0.0.1',resolve));
  const address=probe.address(); assert.ok(address && typeof address !== 'string'); const port=address.port;
  await new Promise<void>(resolve=>probe.close(()=>resolve()));
  const client=new Client({name:'test',version:'1'});
  const server=fileURLToPath(new URL('../dist/server.js',import.meta.url));
  const transport=new StdioClientTransport({command:process.execPath,args:[server,'--live-port',String(port),'--live-origin',origin],env:{...process.env as Record<string,string>,AXIOM_LIVE_TOKEN:token},stderr:'pipe'});
  try {
    await client.connect(transport);
    const a=await connect(port);
    const listed:any=await client.callTool({name:'live_targets',arguments:{}});
    assert.deepEqual(JSON.parse(listed.content[0].text),[a.target]);
    const message=once(a.ws,'message'); const read=client.callTool({name:'live_read',arguments:{target:a.target}});
    const [bytes]:any=await message; const request=JSON.parse(bytes.toString());
    a.ws.send(JSON.stringify({jsonrpc:'2.0',id:request.id,result:{basis:{owner:'owner',generation:'42'},scene:{version:1,objects:[]}}}));
    const result:any=await read; assert.equal(JSON.parse(result.content[0].text).basis.generation,'42');
    const patchMessage=once(a.ws,'message'); const patch=client.callTool({name:'live_patch',arguments:{target:a.target,basis:{owner:'owner',generation:'42'},changes:[]}});
    const [patchBytes]:any=await patchMessage; const patchRequest=JSON.parse(patchBytes.toString());
    assert.deepEqual(patchRequest.params.basis,{owner:'owner',generation:'42'});
    a.ws.send(JSON.stringify({jsonrpc:'2.0',id:patchRequest.id,result:{status:'failed',failed:{outcome:'rejected',code:'STALE'},remainingFrom:0}}));
    const patchResult:any=await patch; assert.equal(JSON.parse(patchResult.content[0].text).failed.code,'STALE');
    const imageMessage=once(a.ws,'message'); const screenshot=client.callTool({name:'live_screenshot',arguments:{target:a.target}});
    const [imageBytes]:any=await imageMessage; const imageRequest=JSON.parse(imageBytes.toString());
    a.ws.send(JSON.stringify({jsonrpc:'2.0',id:imageRequest.id,result:{mimeType:'image/png',data:'iVBORw0KGgo=',width:1,height:1,generation:'42'}}));
    const image:any=await screenshot; assert.equal(image.content[0].mimeType,'image/png');
    const atomic:any=await client.callTool({name:'live_patch_atomic',arguments:{target:a.target,basis:{owner:'owner'},changes:[]}});
    assert.equal(atomic.isError,true); assert.match(atomic.content[0].text,/LIVE_CAPABILITY_UNSUPPORTED/);
    const rereadMessage=once(a.ws,'message'); const reread=client.callTool({name:'live_read',arguments:{target:a.target}});
    const [rereadBytes]:any=await rereadMessage; const rereadRequest=JSON.parse(rereadBytes.toString());
    a.ws.send(JSON.stringify({jsonrpc:'2.0',id:rereadRequest.id,result:{basis:{owner:'owner'},scene:{version:1,objects:[]}}}));
    await reread;
    const writeMessage=once(a.ws,'message'); const write=client.callTool({name:'live_patch',arguments:{target:a.target,basis:{owner:'owner'},changes:[]}});
    await writeMessage; a.ws.terminate(); const failed:any=await write;
    assert.equal(failed.isError,true); assert.match(failed.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);
  } finally { await client.close(); }
});

test('read-only mode and resource limits reject work before dispatch',async()=>{
  const rpc = new LiveRpcServer(token,new Set([origin]),true);
  const port=await rpc.listen(0);
  try {
    const a=await connect(port);
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis:{},changes:[]}),/LIVE_ACCESS_DENIED/);
    assert.throws(()=>rpc.call(a.target,'scene.read',{oversize:'x'.repeat(12*1024*1024)}),/LIVE_LIMIT_EXCEEDED/);
    const pending=rpc.call(a.target,'scene.read').catch(e=>e.message);
    assert.throws(()=>rpc.call(a.target,'scene.read'),/LIVE_BUSY_NOT_DISPATCHED/);
    a.ws.terminate(); assert.match(await pending,/LIVE_TARGET_UNAVAILABLE/);
    const b=await connect(port,{generation:'g2'});
    b.ws.send('x'.repeat(12*1024*1024+1));
    await once(b.ws,'close');
  } finally { await rpc.close(); }
});

test('single in-flight request, timeout fence, late reply and fresh-basis recovery',async()=>{
  const rpc=new LiveRpcServer(token,new Set([origin]),false,40); const port=await rpc.listen(0);
  try {
    const a=await connect(port); const old={owner:'opaque',generation:'1',target:{epoch:'1'}};
    await readPeer(rpc,a,old);
    const sent=once(a.ws,'message'); const first=rpc.call(a.target,'scene.patch',{basis:old,changes:[]});
    const unknown=assert.rejects(first,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    const [bytes]:any=await sent; const request=JSON.parse(bytes.toString());
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis:old,changes:[]}),/LIVE_BUSY_NOT_DISPATCHED/);
    await unknown;
    assert.throws(()=>rpc.call(a.target,'scene.read'),/LIVE_BUSY_NOT_DISPATCHED/);
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis:old,changes:[]}),/LIVE_BUSY_NOT_DISPATCHED/);
    a.ws.send(JSON.stringify({jsonrpc:'2.0',id:request.id,result:{status:'applied',basis:old}}));
    await new Promise(resolve=>setTimeout(resolve,20));
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis:old,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    const fresh={owner:'opaque',generation:'2',target:{epoch:'1'}};
    await readPeer(rpc,a,fresh);
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis:old,changes:[]}),/LIVE_BASIS_MISMATCH_NOT_DISPATCHED/);
    const nextMessage=once(a.ws,'message'); const next=rpc.call(a.target,'scene.patch',{basis:fresh,changes:[]});
    const [nextBytes]:any=await nextMessage; const nextRequest=JSON.parse(nextBytes.toString());
    a.ws.send(JSON.stringify({jsonrpc:'2.0',id:nextRequest.id,result:{status:'applied',basis:fresh}}));
    await next;
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis:fresh,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
  } finally { await rpc.close(); }
});

test('revocation rejects new and undispatched operations while an admitted write is unknown',async()=>{
  const rpc=new LiveRpcServer(token,new Set([origin])); const port=await rpc.listen(0);
  try {
    const a=await connect(port); const {basis}=await readPeer(rpc,a);
    let messages=0; a.ws.on('message',()=>messages++);
    const sent=once(a.ws,'message'); const first=rpc.call(a.target,'scene.patch',{basis,changes:[]});
    const unknown=assert.rejects(first,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await sent;
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis,changes:[]}),/LIVE_BUSY_NOT_DISPATCHED/);
    rpc.revoke(a.target); await unknown;
    assert.throws(()=>rpc.call(a.target,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis,changes:[]}),/LIVE_TARGET_UNAVAILABLE/);
    assert.equal(messages,1);
  } finally { await rpc.close(); }
});

test('in-flight limits are per target and an unknown partial outcome consumes the read',async()=>{
  const rpc=new LiveRpcServer(token,new Set([origin]));const port=await rpc.listen(0);
  try {
    const a=await connect(port);const b=await connect(port,{sessionId:'other',canvasId:'other'});
    const [aRead,bRead]=await Promise.all([readPeer(rpc,a,{owner:'a'}),readPeer(rpc,b,{owner:'b'})]);
    const aMessage=once(a.ws,'message'),bMessage=once(b.ws,'message');
    const aWrite=rpc.call(a.target,'scene.patch',{basis:aRead.basis,changes:[]});
    const bWrite=rpc.call(b.target,'scene.patch',{basis:bRead.basis,changes:[]});
    const [aBytes]:any=await aMessage;const [bBytes]:any=await bMessage;
    const aRequest=JSON.parse(aBytes.toString()),bRequest=JSON.parse(bBytes.toString());
    a.ws.send(JSON.stringify({jsonrpc:'2.0',id:aRequest.id,result:{status:'failed',failed:{outcome:'unknown'}}}));
    b.ws.send(JSON.stringify({jsonrpc:'2.0',id:bRequest.id,result:{status:'applied'}}));
    assert.equal((await aWrite).failed.outcome,'unknown');await bWrite;
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis:aRead.basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    assert.throws(()=>rpc.call(b.target,'scene.patch',{basis:bRead.basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
  } finally {await rpc.close();}
});
