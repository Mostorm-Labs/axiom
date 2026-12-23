import {test} from 'node:test';
import assert from 'node:assert/strict';
import {once} from 'node:events';
import WebSocket, {WebSocketServer} from 'ws';
import {LiveRpcServer} from '../dist/index.js';

const origin='http://localhost:5173', token='isolated-credential-for-loopback-tests-only';
const registration=(canvasId:string)=>({sessionId:'session',canvasId,generation:'fresh',capabilities:['scene.read','scene.patch']});

async function setup() {
  const rpc=new LiveRpcServer(token,new Set([origin]));const port=await rpc.listen(0);
  const sockets=new WebSocketServer({host:'127.0.0.1',port:0});await once(sockets,'listening');
  const address=sockets.address();assert.ok(address && typeof address!=='string');
  const contexts=new Map<object,{peerId:string,socket:WebSocket,live:boolean,grants:Set<string>}>();
  const adapter=rpc.enableTrustedTransport({
    resolve:handle=>{const c=contexts.get(handle);return c?.live ? {peerId:c.peerId,socket:c.socket} : null;},
    isLive:handle=>contexts.get(handle)?.live===true,
    authorize:(handle,board,action)=>contexts.get(handle)?.grants.has(`${board.canvasId}:${action}`)===true,
  });
  const connect=async(peerId:string,boards:string[])=>{
    const accepted=once(sockets,'connection');const client=new WebSocket(`ws://127.0.0.1:${address.port}`);await once(client,'open');
    const [socket]=await accepted as [WebSocket];const handle={};
    const grants=new Set(boards.flatMap(b=>['register','read','write'].map(a=>`${b}:${a}`)));
    const context={peerId,socket,live:true,grants};contexts.set(handle,context);
    return {handle,context,client};
  };
  const close=async()=>{adapter.close();for(const client of sockets.clients)client.terminate();await rpc.close();await new Promise<void>(resolve=>sockets.close(()=>resolve()));};
  return {rpc,adapter,connect,contexts,close,port};
}
async function read(rpc:LiveRpcServer, target:any, client:WebSocket, owner:string) {
  const sent=once(client,'message');const result=rpc.call(target,'scene.read');
  const [data]:any=await sent;const request=JSON.parse(data.toString());
  client.send(JSON.stringify({jsonrpc:'2.0',id:request.id,result:{basis:{owner},scene:{version:1,objects:[]}}}));
  return result;
}

test('verified handles bind boards to a device and isolate authorizations',async()=>{
  const x=await setup();
  try {
    const a=await x.connect('device-a',['a']),b=await x.connect('device-b',['b']),foreign=await x.connect('device-b',['a']);
    assert.throws(()=>x.adapter.register({},registration('a')),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>x.adapter.register(a.handle,{...registration('a'),peerId:'device-b'} as any),/LIVE_TARGET_INVALID/);
    assert.throws(()=>x.adapter.register(b.handle,registration('a')),/LIVE_TARGET_UNAVAILABLE/);
    const ta=x.adapter.register(a.handle,registration('a')),tb=x.adapter.register(b.handle,registration('b'));
    assert.throws(()=>x.adapter.register(foreign.handle,registration('a')),/LIVE_TARGET_UNAVAILABLE/);
    assert.deepEqual(x.rpc.select(ta),ta);assert.deepEqual(x.rpc.select(tb),tb);
    const ar=await read(x.rpc,ta,a.client,'a'),br=await read(x.rpc,tb,b.client,'b');
    assert.throws(()=>x.rpc.call(ta,'scene.patch',{basis:br.basis,changes:[]}),/LIVE_BASIS_MISMATCH_NOT_DISPATCHED/);
    a.context.grants.delete('a:write');assert.throws(()=>x.rpc.call(ta,'scene.patch',{basis:ar.basis,changes:[]}),/LIVE_TARGET_UNAVAILABLE/);
    assert.deepEqual(x.rpc.select(tb),tb);
    a.context.grants.delete('a:read');assert.equal(x.rpc.targets().some(t=>t.canvasId==='a'),false);
    assert.equal(x.rpc.sessions().flatMap(s=>s.canvases).some(c=>c.target.canvasId==='a'),false);
    assert.throws(()=>x.rpc.select(ta),/LIVE_TARGET_UNAVAILABLE/);
    a.context.grants.delete('a:register');assert.equal(x.rpc.targets().some(t=>t.canvasId==='a'),false);
    assert.throws(()=>x.rpc.call(ta,'scene.read'),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>x.adapter.register(foreign.handle,registration('a')),/LIVE_TARGET_UNAVAILABLE/);
    x.adapter.revokeDevice('device-b');assert.throws(()=>x.rpc.select(tb),/LIVE_TARGET_UNAVAILABLE/);
  } finally {await x.close();}
});

test('disconnect fences in-flight writes, reconnect requires reauthentication and fresh read',async()=>{
  const x=await setup();
  try {
    const a=await x.connect('device-a',['a']);const old=x.adapter.register(a.handle,registration('a'));
    const basis=(await read(x.rpc,old,a.client,'old')).basis;
    const sent=once(a.client,'message');const write=x.rpc.call(old,'scene.patch',{basis,changes:[]});
    const unknown=assert.rejects(write,/LIVE_WRITE_OUTCOME_UNKNOWN/);await sent;
    x.adapter.disconnect(a.handle);await unknown;
    assert.throws(()=>x.rpc.select(old),/LIVE_TARGET_UNAVAILABLE/);
    const b=await x.connect('device-b',['a']);assert.throws(()=>x.adapter.register(b.handle,registration('a')),/LIVE_TARGET_UNAVAILABLE/);
    const fresh=await x.connect('device-a',['a']);const current=x.adapter.register(fresh.handle,registration('a'));
    assert.notEqual(current.connectionId,old.connectionId);
    assert.throws(()=>x.rpc.call(current,'scene.patch',{basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    const result=await read(x.rpc,current,fresh.client,'new');assert.equal(result.basis.owner,'new');
    x.adapter.revokeBoard(fresh.handle,current);assert.throws(()=>x.rpc.select(current),/LIVE_TARGET_UNAVAILABLE/);
  } finally {await x.close();}
});

test('revoked liveness is checked at response and before every dispatch',async()=>{
  const x=await setup();
  try {
    const a=await x.connect('device-a',['a']);const target=x.adapter.register(a.handle,registration('a'));
    const sent=once(a.client,'message'), pending=x.rpc.call(target,'scene.read');
    const rejected=assert.rejects(pending,/LIVE_TARGET_UNAVAILABLE/);const [data]:any=await sent;
    a.context.live=false;a.client.send(JSON.stringify({jsonrpc:'2.0',id:JSON.parse(data.toString()).id,result:{basis:{secret:'not-returned'}}}));
    await rejected;assert.deepEqual(x.rpc.targets(),[]);
    assert.throws(()=>x.rpc.select(target),/LIVE_TARGET_UNAVAILABLE/);
  } finally {await x.close();}
});

test('same-device supersession fences old in-flight work without changing another board',async()=>{
  const x=await setup();
  try {
    const a=await x.connect('device-a',['a']),b=await x.connect('device-b',['b']);
    const ta=x.adapter.register(a.handle,registration('a')),tb=x.adapter.register(b.handle,registration('b'));
    const basis=(await read(x.rpc,ta,a.client,'a')).basis;
    const sent=once(a.client,'message'),pending=x.rpc.call(ta,'scene.patch',{basis,changes:[]});
    const unknown=assert.rejects(pending,/LIVE_WRITE_OUTCOME_UNKNOWN/);await sent;
    const replacement=await x.connect('device-a',['a']);const next=x.adapter.register(replacement.handle,registration('a'));
    await unknown;assert.notEqual(ta.connectionId,next.connectionId);
    assert.throws(()=>x.rpc.select(ta),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>x.rpc.call(next,'scene.patch',{basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    assert.deepEqual(x.rpc.select(tb),tb);x.adapter.close();
    assert.throws(()=>x.rpc.select(next),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>x.rpc.select(tb),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>x.adapter.register(replacement.handle,registration('a')),/LIVE_TARGET_UNAVAILABLE/);
  } finally {await x.close();}
});

test('authorization is rechecked after serialization hooks and before dispatch',async()=>{
  const x=await setup();
  try {
    const a=await x.connect('device-a',['a']);const target=x.adapter.register(a.handle,registration('a'));
    const basis=(await read(x.rpc,target,a.client,'a')).basis;
    let received=0;a.client.on('message',()=>received++);
    const value={toJSON:()=>{a.context.live=false;return {};}};
    assert.throws(()=>x.rpc.call(target,'scene.patch',{basis,changes:[value]}),/LIVE_TARGET_UNAVAILABLE/);
    assert.equal(received,0);
  } finally {await x.close();}
});

test('loopback and trusted registrations cannot displace each other',async()=>{
  const x=await setup();
  const local=async(board:string)=>{
    const ws=new WebSocket(`ws://127.0.0.1:${x.port}/`,{origin});await once(ws,'open');
    ws.send(JSON.stringify({jsonrpc:'2.0',id:'r',method:'session.register',params:{protocol:'axiom-live/1',token,...registration(board)}}));
    return ws;
  };
  try {
    const a=await x.connect('device-a',['a','b']);const ta=x.adapter.register(a.handle,registration('a'));
    const blocked=await local('a');await once(blocked,'close');assert.deepEqual(x.rpc.select(ta),ta);
    x.adapter.disconnect(a.handle);
    const stillBlocked=await local('a');await once(stillBlocked,'close');
    const l=await local('b');const [reply]:any=await once(l,'message');
    const target={sessionId:'session',canvasId:'b',connectionId:JSON.parse(reply.toString()).result.connectionId};
    const b=await x.connect('device-a',['b']);assert.throws(()=>x.adapter.register(b.handle,registration('b')),/LIVE_TARGET_UNAVAILABLE/);
    assert.deepEqual(x.rpc.select(target),target);l.terminate();
  } finally {await x.close();}
});

const frame=(board:string,extra:any={})=>({jsonrpc:'2.0',id:'r1',method:'session.register',params:{protocol:'axiom-live-trusted/1',...registration(board),...extra}});
test('wire registration confirms on the same socket before publishing the target',async()=>{
  const x=await setup();
  try {
    const a=await x.connect('device-a',['a']);let target:any,release:any;
    const original=a.context.socket.send.bind(a.context.socket);
    (a.context.socket as any).send=(data:any,callback:any)=>original(data,(error:any)=>{release=()=>callback(error);});
    x.adapter.beginRegistration(a.handle,{onRegistered:t=>{target=t;}});
    const ack=once(a.client,'message');a.client.send(JSON.stringify(frame('a')));
    const [bytes]:any=await ack;const message=JSON.parse(bytes.toString());
    assert.equal(message.result.protocol,'axiom-live-trusted/1');assert.deepEqual(x.rpc.targets(),[]);
    assert.throws(()=>x.rpc.select({sessionId:'session',canvasId:'a',connectionId:message.result.connectionId}),/LIVE_TARGET_UNAVAILABLE/);
    release();assert.equal(target.connectionId,message.result.connectionId);
    assert.deepEqual(x.rpc.select(target),target);assert.equal((await read(x.rpc,target,a.client,'a')).basis.owner,'a');
    const closed=once(a.client,'close');a.client.send(JSON.stringify(frame('a')));await closed;
    assert.throws(()=>x.rpc.select(target),/LIVE_TARGET_UNAVAILABLE/);
  } finally {await x.close();}
});

test('wire registration rejects ungranted, spoofed, invalid, duplicated and timed-out attempts',async()=>{
  const x=await setup();
  try {
    for (const request of [frame('b'),frame('a',{peerId:'device-b'}),frame('a',{token:'credential'}),frame('a',{protocol:'axiom-live/1'})]) {
      const a=await x.connect('device-a',['a']);x.adapter.beginRegistration(a.handle);
      const response=once(a.client,'message'),closed=once(a.client,'close');a.client.send(JSON.stringify(request));
      const [raw]:any=await response;assert.deepEqual(JSON.parse(raw.toString()).error,{code:-32002,message:'REGISTRATION_REJECTED'});
      await closed;assert.deepEqual(x.rpc.targets(),[]);
    }
    const a=await x.connect('device-a',['a']);x.adapter.beginRegistration(a.handle,{timeoutMs:20});
    assert.throws(()=>x.adapter.beginRegistration(a.handle),/LIVE_TARGET_UNAVAILABLE/);
    const closed=once(a.client,'close');await closed;assert.deepEqual(x.rpc.targets(),[]);
    const b=await x.connect('device-a',['a']);x.adapter.beginRegistration(b.handle);
    const closedB=once(b.client,'close');b.client.send(Buffer.from('binary'));await closedB;
    assert.deepEqual(x.rpc.targets(),[]);
    const swapped=await x.connect('device-a',['a']);x.adapter.beginRegistration(swapped.handle);
    swapped.context.peerId='device-b';const rejected=once(swapped.client,'message'), closedSwap=once(swapped.client,'close');
    swapped.client.send(JSON.stringify(frame('a')));const [raw]:any=await rejected;
    assert.equal(JSON.parse(raw.toString()).error.message,'REGISTRATION_REJECTED');await closedSwap;
  } finally {await x.close();}
});

test('wire reconnect fences old connection and denies old frames and revoked grants',async()=>{
  const x=await setup();
  try {
    const a=await x.connect('device-a',['a']);let old:any;x.adapter.beginRegistration(a.handle,{onRegistered:t=>old=t});
    const ack=once(a.client,'message');a.client.send(JSON.stringify(frame('a')));await ack;
    assert.ok(old);const basis=(await read(x.rpc,old,a.client,'old')).basis;
    const sent=once(a.client,'message'),write=x.rpc.call(old,'scene.patch',{basis,changes:[]});
    const unknown=assert.rejects(write,/LIVE_WRITE_OUTCOME_UNKNOWN/);const [oldBytes]:any=await sent;const oldId=JSON.parse(oldBytes.toString()).id;
    x.adapter.disconnect(a.handle);await unknown;
    const b=await x.connect('device-a',['a']);let current:any;x.adapter.beginRegistration(b.handle,{onRegistered:t=>current=t});
    const ack2=once(b.client,'message');b.client.send(JSON.stringify(frame('a')));await ack2;
    assert.notEqual(current.connectionId,old.connectionId);assert.throws(()=>x.rpc.select(old),/LIVE_TARGET_UNAVAILABLE/);
    assert.throws(()=>x.rpc.call(current,'scene.patch',{basis,changes:[]}),/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    const request=once(b.client,'message'),freshRead=x.rpc.call(current,'scene.read');
    const [requestBytes]:any=await request;const requestId=JSON.parse(requestBytes.toString()).id;
    b.client.send(JSON.stringify({jsonrpc:'2.0',id:oldId,result:{basis:{owner:'stale'}}}));
    b.client.send(JSON.stringify({jsonrpc:'2.0',id:requestId,result:{basis:{owner:'fresh'}}}));
    assert.equal((await freshRead).basis.owner,'fresh');
    b.context.grants.delete('a:register');x.adapter.revokeBoard(b.handle,current);
    assert.throws(()=>x.rpc.select(current),/LIVE_TARGET_UNAVAILABLE/);
  } finally {await x.close();}
});

test('pending confirmations cannot survive duplicate frames or device revocation',async()=>{
  const x=await setup();
  try {
    for (const action of ['duplicate','revoke']) {
      const a=await x.connect('device-a',[action]);let release:any,registered=false;
      const original=a.context.socket.send.bind(a.context.socket);
      (a.context.socket as any).send=(data:any,callback:any)=>original(data,(error:any)=>{release=()=>callback(error);});
      x.adapter.beginRegistration(a.handle,{onRegistered:()=>{registered=true;}});
      const ack=once(a.client,'message');a.client.send(JSON.stringify(frame(action)));await ack;
      const closed=once(a.client,'close');
      if(action==='duplicate') a.client.send(JSON.stringify(frame(action))); else x.adapter.revokeDevice('device-a');
      await closed;release();assert.equal(registered,false);assert.deepEqual(x.rpc.targets(),[]);
    }
    const b=await x.connect('device-b',['b']);x.adapter.beginRegistration(b.handle);
    const closed=once(b.client,'close');await x.rpc.close();await closed;assert.deepEqual(x.rpc.targets(),[]);
  } finally {await x.close();}
});
