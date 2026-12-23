import {test} from 'node:test';
import assert from 'node:assert/strict';
import {once} from 'node:events';
import WebSocket from 'ws';
import {LiveRpcServer} from '../dist/live-rpc.js';

const token='isolated-test-credential-not-a-real-secret', origin='http://localhost:5173';
async function connect(port:number, sessionId:string, canvasId:string, capabilities=['scene.read','scene.patch']) {
  const ws=new WebSocket(`ws://127.0.0.1:${port}/`,{origin}); await once(ws,'open');
  const response=once(ws,'message');
  ws.send(JSON.stringify({jsonrpc:'2.0',id:1,method:'session.register',params:{protocol:'axiom-live/1',token,sessionId,canvasId,generation:'g',capabilities,sessionName:'same',canvasName:'same'}}));
  const [data]:any=await response;
  return {ws,target:{sessionId,canvasId,connectionId:JSON.parse(data.toString()).result.connectionId}};
}
async function read(rpc:LiveRpcServer, peer:Awaited<ReturnType<typeof connect>>, owner:string) {
  const message=once(peer.ws,'message'), promise=rpc.call(peer.target,'scene.read');
  const [data]:any=await message; const request=JSON.parse(data.toString());
  peer.ws.send(JSON.stringify({jsonrpc:'2.0',id:request.id,result:{basis:{owner},scene:{version:1,objects:[]}}}));
  return promise;
}

test('session and canvas lifecycle uses opaque IDs, exact selection and per-target capabilities',async()=>{
  const rpc=new LiveRpcServer(token,new Set([origin]));const port=await rpc.listen(0);
  try {
    const a=await connect(port,'s1','a'), b=await connect(port,'s1','b',['scene.read']), c=await connect(port,'s2','a');
    const sessions=rpc.sessions();assert.equal(sessions.length,2);assert.equal(sessions[0].canvases.length,2);
    assert.ok(sessions.flatMap(s=>s.canvases).every(x=>x.canvasName==='same'&&x.sessionName==='same'));
    assert.deepEqual(rpc.select(a.target),a.target);
    assert.throws(()=>rpc.select({...a.target,canvasId:'b'}),/LIVE_TARGET_UNAVAILABLE/);
    const aRead=await read(rpc,a,'a'), bRead=await read(rpc,b,'b');
    assert.throws(()=>rpc.call(a.target,'scene.patch',{basis:bRead.basis,changes:[]}),/LIVE_BASIS_MISMATCH_NOT_DISPATCHED/);
    assert.throws(()=>rpc.call(b.target,'scene.patch',{basis:bRead.basis,changes:[]}),/LIVE_CAPABILITY_UNSUPPORTED/);
    const request=once(a.ws,'message'), write=rpc.call(a.target,'scene.patch',{basis:aRead.basis,changes:[]});
    const [data]:any=await request; a.ws.send(JSON.stringify({jsonrpc:'2.0',id:JSON.parse(data.toString()).id,result:{status:'applied'}})); await write;
    const closed=once(a.ws,'close');a.ws.close();await closed;
    assert.throws(()=>rpc.select(a.target),/LIVE_TARGET_UNAVAILABLE/);
    const next=await connect(port,'s1','a');assert.notEqual(next.target.connectionId,a.target.connectionId);
    assert.throws(()=>rpc.select(a.target),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>rpc.call(next.target,'scene.patch',{basis:aRead.basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    rpc.revoke(next.target);assert.throws(()=>rpc.select(next.target),/LIVE_TARGET_UNAVAILABLE/);
    assert.deepEqual(rpc.select(b.target),b.target);assert.deepEqual(rpc.select(c.target),c.target);
  } finally {await rpc.close();}
});
