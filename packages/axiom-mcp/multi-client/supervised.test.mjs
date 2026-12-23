import { test } from 'node:test';
import assert from 'node:assert/strict';
import { execFileSync, spawn } from 'node:child_process';
import { connect } from 'node:net';
import { once } from 'node:events';
import { mkdtemp, realpath, rm } from 'node:fs/promises';
import { createInterface } from 'node:readline';
import { tmpdir } from 'node:os';
import path from 'node:path';
import WebSocket from 'ws';
import { Client } from '@modelcontextprotocol/sdk/client/index.js';
import { StdioClientTransport } from '@modelcontextprotocol/sdk/client/stdio.js';

const installed=process.env.AXIOM_SHARED_TEST_PACKAGE;
const readToken='read-client-credential-32-bytes-test';
const writeToken='write-client-credential-32-bytes-test';
const agentToken='explicit-agent-credential-32-bytes-test';
const origin='http://localhost:5173';
const basis={owner:'isolated-test',generation:'42'};
function monitor(child) {
  const queue=[], waiting=[];
  createInterface({input:child.stdout}).on('line',line=>{
    const msg=JSON.parse(line); if(waiting.length)waiting.shift()(msg); else queue.push(msg);
  });
  return async type=>{
    while(true) { const msg=queue.length?queue.shift():await new Promise(resolve=>waiting.push(resolve)); if(msg.type===type)return msg; }
  };
}
function supervisor(dir) {
  const grants=[{token:readToken,targets:[{sessionId:'s',canvasId:'c',permissions:['read']}]},{token:writeToken,targets:[{sessionId:'s',canvasId:'c',permissions:['read','write']}]}];
  const child=spawn(path.join(installed,'../../.bin/axiom-mcp-shared-owner'),[dir,'0',origin],{env:{...process.env,AXIOM_LIVE_TOKEN:agentToken,AXIOM_SHARED_GRANTS:JSON.stringify(grants)},stdio:['pipe','pipe','pipe']});
  let errors=''; child.stderr.on('data',b=>errors+=b);
  return {child,next:monitor(child),exited:once(child,'exit'),errors:()=>errors};
}
async function client(dir,token) {
  const c=new Client({name:'installed-stdio-test',version:'1'});
  await c.connect(new StdioClientTransport({command:path.join(installed,'../../.bin/axiom-mcp-shared-stdio'),args:[dir],env:{...process.env,AXIOM_IPC_TOKEN:token},stderr:'pipe'}));
  return c;
}
async function agent(port,onRequest) {
  const ws=new WebSocket(`ws://127.0.0.1:${port}/`,{origin}); await once(ws,'open');
  const registered=once(ws,'message');
  ws.send(JSON.stringify({jsonrpc:'2.0',id:'register',method:'session.register',params:{protocol:'axiom-live/1',token:agentToken,sessionId:'s',canvasId:'c',generation:'1',capabilities:['scene.read','scene.patch']}}));
  const [data]=await registered; const result=JSON.parse(data.toString()).result; assert.ok(result?.connectionId);
  ws.on('message',data=>onRequest(ws,JSON.parse(data.toString())));
  return {ws,target:{sessionId:'s',canvasId:'c',connectionId:result.connectionId}};
}
const call=(c,name,args={})=>c.callTool({name,arguments:args});
const value=res=>JSON.parse(res.content[0].text);
async function waitReady(c) {
  for(let i=0;i<80;i++) {
    const response=await call(c,'live_targets');
    if(!response.isError) return value(response);
    await new Promise(r=>setTimeout(r,50));
  }
  throw new Error('client did not reconnect');
}
function alive(pid) { try { process.kill(pid,0); return true; } catch(e) { if(e.code==='ESRCH')return false; throw e; } }
async function waitGone(pid) { for(let i=0;i<100 && alive(pid);i++)await new Promise(r=>setTimeout(r,20)); assert.equal(alive(pid),false); }
function lockChild(pid) {
  const lines=execFileSync('ps',['-eo','pid=,ppid=,command='],{encoding:'utf8'}).split('\n');
  for(const line of lines) { const match=line.trim().match(/^(\d+)\s+(\d+)\s+(.+)$/); if(match && Number(match[2])===pid && match[3].includes('lock.py'))return Number(match[1]); }
  throw new Error('owner lock helper not found');
}

test('installed package supervises two continuous stdio clients and fences writes across crash', {timeout:30000,skip:!installed},async()=>{
  const dir=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-supervised-')));
  let sup,a,b,firstAgent,secondAgent,firstOwner,secondOwner,writeCount=0,admitted;
  const respond=(ws,msg)=>{
    if(msg.method==='scene.read')ws.send(JSON.stringify({jsonrpc:'2.0',id:msg.id,result:{basis,scene:{version:1,objects:[]}}}));
    if(msg.method==='scene.patch') { writeCount++; if(writeCount===1)admitted(); else ws.send(JSON.stringify({jsonrpc:'2.0',id:msg.id,result:{status:'applied'}})); }
  };
  try {
    sup=supervisor(dir); firstOwner=await sup.next('ready'); const firstLock=lockChild(firstOwner.pid);
    firstAgent=await agent(firstOwner.port,respond);
    [a,b]=await Promise.all([client(dir,readToken),client(dir,writeToken)]);
    assert.deepEqual(value(await call(a,'live_targets')),[firstAgent.target]);
    assert.deepEqual(value(await call(b,'live_targets')),[firstAgent.target]);
    assert.deepEqual(value(await call(b,'live_read',{target:firstAgent.target})).basis,basis);
    const sent=new Promise(resolve=>admitted=resolve);
    const pending=call(b,'live_patch',{target:firstAgent.target,basis,changes:[]});
    await sent; process.kill(firstOwner.pid,'SIGKILL');
    const unknown=await pending; assert.equal(unknown.isError,true); assert.match(unknown.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    const retry=await sup.next('restarting'); assert.equal(retry.attempt,1); assert.equal(retry.delayMs,100);
    secondOwner=await sup.next('ready'); assert.notEqual(secondOwner.pid,firstOwner.pid); assert.equal(secondOwner.restarted,true); await waitGone(firstLock);
    const secondLock=lockChild(secondOwner.pid);
    secondAgent=await agent(secondOwner.port,respond);
    assert.deepEqual(await waitReady(a),[]); assert.deepEqual(await waitReady(b),[]);
    assert.equal((await call(b,'live_read',{target:firstAgent.target})).isError,true);
    sup.child.stdin.write(JSON.stringify({type:'authorize',requestId:'foreign',sessionId:'s',canvasId:'other'})+'\n');
    assert.equal((await sup.next('authorization-denied')).requestId,'foreign');
    // The replacement does not restore access or accept reads before reauthorization.
    assert.equal((await call(b,'live_read',{target:secondAgent.target})).isError,true);
    assert.equal((await call(b,'live_patch',{target:secondAgent.target,basis,changes:[]})).isError,true);
    sup.child.stdin.write(JSON.stringify({type:'authorize',requestId:'grant',sessionId:'s',canvasId:'c'})+'\n');
    assert.equal((await sup.next('authorized')).requestId,'grant');
    assert.deepEqual(value(await call(a,'live_targets')),[secondAgent.target]);
    assert.equal((await call(b,'live_patch',{target:secondAgent.target,basis,changes:[]})).isError,true);
    await call(a,'live_read',{target:secondAgent.target});
    assert.equal((await call(a,'live_patch',{target:secondAgent.target,basis,changes:[]})).isError,true);
    assert.equal((await call(b,'live_patch',{target:secondAgent.target,basis,changes:[]})).isError,true);
    await call(b,'live_read',{target:secondAgent.target});
    const applied=await call(b,'live_patch',{target:secondAgent.target,basis,changes:[]}); assert.notEqual(applied.isError,true);
    assert.equal(writeCount,2);
    sup.child.stdin.write('{"type":"shutdown"}\n'); await sup.next('stopped'); await sup.exited;
    await waitGone(secondOwner.pid); await waitGone(secondLock); sup=undefined;
  } finally {
    await Promise.allSettled([a?.close(),b?.close()]); firstAgent?.ws.terminate(); secondAgent?.ws.terminate();
    if(sup && sup.child.exitCode===null && sup.child.signalCode===null) { sup.child.kill('SIGTERM'); await once(sup.child,'exit'); }
    await rm(dir,{recursive:true,force:true});
  }
});

test('restart budget is bounded and a dead supervisor leaves no owner', {timeout:30000,skip:!installed},async()=>{
  const dir=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-budget-')));
  let sup;
  try {
    sup=supervisor(dir); let info=await sup.next('ready');
    for(let i=1;i<=5;i++) {
      process.kill(info.pid,'SIGKILL'); const event=await sup.next('restarting');
      assert.equal(event.attempt,i); assert.equal(event.delayMs,Math.min(100*2**(i-1),1600));
      info=await sup.next('ready');
    }
    process.kill(info.pid,'SIGKILL'); await sup.next('restart-exhausted'); await sup.next('stopped'); await sup.exited; sup=undefined;
    const normal=supervisor(dir); sup=normal; info=await normal.next('ready');
    const normalLock=lockChild(info.pid); process.kill(info.pid,'SIGTERM'); await normal.next('stopped'); await normal.exited; await waitGone(normalLock); sup=undefined;
    const another=supervisor(dir); sup=another; info=await another.next('ready'); const lastLock=lockChild(info.pid);
    another.child.kill('SIGKILL'); await another.exited;
    await waitGone(info.pid); await waitGone(lastLock); sup=undefined;
  } finally {
    if(sup && sup.child.exitCode===null && sup.child.signalCode===null) {sup.child.kill('SIGTERM'); await once(sup.child,'exit');}
    await rm(dir,{recursive:true,force:true});
  }
});

test('duplicate in-flight request IDs close the IPC session before further dispatch', {timeout:15000,skip:!installed},async()=>{
  const dir=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-duplicate-')));
  let sup,peer,socket,writes=0;
  try {
    sup=supervisor(dir); const info=await sup.next('ready');
    peer=await agent(info.port,(_ws,msg)=>{if(msg.method==='scene.patch')writes++;});
    socket=connect(path.join(dir,'broker.sock')); await once(socket,'connect');
    const lines=createInterface({input:socket,crlfDelay:Infinity});
    let line=once(lines,'line'); socket.write(JSON.stringify({token:writeToken})+'\n'); assert.equal(JSON.parse((await line)[0]).ready,true);
    line=once(lines,'line');
    socket.write(JSON.stringify({jsonrpc:'2.0',id:'init',method:'initialize',params:{protocolVersion:'2025-06-18',capabilities:{},clientInfo:{name:'duplicate-test',version:'1'}}})+'\n');
    assert.ok(JSON.parse((await line)[0]).result);
    const closed=once(socket,'close');
    socket.write([
      {jsonrpc:'2.0',method:'notifications/initialized'},
      {jsonrpc:'2.0',id:'same',method:'tools/call',params:{name:'live_read',arguments:{target:peer.target}}},
      {jsonrpc:'2.0',id:'same',method:'tools/call',params:{name:'live_targets',arguments:{}}},
      {jsonrpc:'2.0',id:'third',method:'tools/call',params:{name:'live_patch',arguments:{target:peer.target,basis,changes:[]}}},
    ].map(m=>JSON.stringify(m)+'\n').join(''));
    await closed; assert.equal(writes,0);
    sup.child.stdin.write('{"type":"shutdown"}\n'); await sup.next('stopped'); await sup.exited; sup=undefined;
  } finally {
    socket?.destroy(); peer?.ws.terminate();
    if(sup && sup.child.exitCode===null && sup.child.signalCode===null) {sup.child.kill('SIGTERM'); await sup.exited;}
    await rm(dir,{recursive:true,force:true});
  }
});

test('stdio stops after bounded reconnect attempts when no owner exists', {timeout:20000,skip:!installed},async()=>{
  const dir=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-no-owner-')));
  let child;
  try {
    const started=Date.now();
    child=spawn(path.join(installed,'../../.bin/axiom-mcp-shared-stdio'),[dir],{env:{...process.env,AXIOM_IPC_TOKEN:readToken},stdio:['pipe','pipe','pipe']});
    const [code]=await once(child,'exit');
    assert.equal(code,0); assert.ok(Date.now()-started>=8000);
  } finally {
    if(child && child.exitCode===null && child.signalCode===null) {child.kill('SIGTERM'); await once(child,'exit');}
    await rm(dir,{recursive:true,force:true});
  }
});
