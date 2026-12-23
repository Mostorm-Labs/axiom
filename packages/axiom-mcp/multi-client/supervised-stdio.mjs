#!/usr/bin/env node
import { connect } from 'node:net';
import { lstat } from 'node:fs/promises';
import { randomUUID } from 'node:crypto';
import path from 'node:path';
import { privateDirectory } from './ipc.mjs';

const MAX=12*1024*1024, reads=new Set(['live_targets','live_sessions','live_select','live_read','live_screenshot']);
const directory=process.argv[2], token=process.env.AXIOM_IPC_TOKEN;
if(process.argv.length!==3 || typeof token!=='string' || Buffer.byteLength(token)<32)throw new Error('IPC_CONFIG_INVALID');
await privateDirectory(directory);
const socketPath=path.join(directory,'broker.sock');
let socket, timer, authTimer, ended=false, connected=false, initialized=false, initial, handshakeId, attempts=0;
let input=Buffer.alloc(0), output=Buffer.alloc(0);
const pending=new Map();
process.stdin.pause();
function respond(id,request,dispatched) {
  const message=dispatched && request.write?'LIVE_WRITE_OUTCOME_UNKNOWN':'LIVE_TARGET_UNAVAILABLE';
  const response=request.tool?{result:{isError:true,content:[{type:'text',text:message}]}}:{error:{code:-32000,message}};
  process.stdout.write(JSON.stringify({jsonrpc:'2.0',id,...response})+'\n');
}
function finish() {
  if(ended)return; ended=true; clearTimeout(timer); clearTimeout(authTimer);
  for(const [id,request] of pending)respond(id,request,true);
  pending.clear(); socket?.destroy(); process.stdin.pause(); process.stdout.end();
}
function lost(current) {
  if(ended || current!==socket)return;
  connected=false; clearTimeout(authTimer); output=Buffer.alloc(0); handshakeId=undefined;
  for(const [id,request] of pending)respond(id,request,true);
  pending.clear();
  if(initial && !initialized) { finish(); return; }
  if(attempts>=12) { finish(); return; }
  const delay=Math.min(100*2**attempts,1000); attempts++;
  timer=setTimeout(()=>void open(),delay);
}
async function open() {
  if(ended)return;
  try {
    await privateDirectory(directory);
    const stat=await lstat(socketPath);
    if(!stat.isSocket() || stat.uid!==process.getuid() || (stat.mode&0o077))throw new Error('IPC_SOCKET_INVALID');
  } catch {
    if(attempts>=12) { finish(); return; }
    const delay=Math.min(100*2**attempts,1000); attempts++; timer=setTimeout(()=>void open(),delay); return;
  }
  if(ended)return;
  const current=connect(socketPath); socket=current;
  let authenticated=false;
  authTimer=setTimeout(()=>current.destroy(),5000);
  current.on('error',()=>{}); current.on('close',()=>lost(current));
  current.on('connect',()=>current.write(JSON.stringify({token})+'\n'));
  current.on('data',chunk=>{
    if(current!==socket || ended)return;
    output=Buffer.concat([output,chunk]);
    if(output.length>MAX) { current.destroy(); return; }
    let i;
    while((i=output.indexOf(10))!==-1) {
      const line=output.subarray(0,i); output=output.subarray(i+1);
      let msg; try { msg=JSON.parse(line.toString()); } catch { current.destroy(); return; }
      if(!authenticated) {
        if(msg?.ready!==true) { current.destroy(); return; }
        authenticated=true; clearTimeout(authTimer);
        if(initialized) { handshakeId='resume-'+randomUUID(); current.write(JSON.stringify({...initial,id:handshakeId})+'\n'); }
        else { connected=true; attempts=0; process.stdin.resume(); }
        continue;
      }
      if(handshakeId!==undefined) {
        if(msg.id!==handshakeId || !msg.result || msg.error) { current.destroy(); return; }
        handshakeId=undefined;
        current.write(JSON.stringify({jsonrpc:'2.0',method:'notifications/initialized'})+'\n');
        connected=true; attempts=0; continue;
      }
      if(Object.hasOwn(msg,'id') && !msg.method)pending.delete(msg.id);
      process.stdout.write(Buffer.concat([line,Buffer.from('\n')]));
    }
  });
}
process.stdin.on('data',chunk=>{
  input=Buffer.concat([input,chunk]);
  if(input.length>MAX) { finish(); return; }
  let i;
  while((i=input.indexOf(10))!==-1) {
    const line=input.subarray(0,i); input=input.subarray(i+1);
    let msg; try { msg=JSON.parse(line.toString()); } catch { finish(); return; }
    if(!msg || msg.jsonrpc!=='2.0') { finish(); return; }
    if(msg.method==='initialize') initial=msg;
    if(msg.method==='notifications/initialized') initialized=true;
    const hasId=Object.hasOwn(msg,'id') && !!msg.method;
    const request={tool:msg.method==='tools/call',write:msg.method==='tools/call'&&!reads.has(msg.params?.name)};
    if(!connected) { if(hasId)respond(msg.id,request,false); continue; }
    if(hasId)pending.set(msg.id,request);
    socket.write(Buffer.concat([line,Buffer.from('\n')]));
  }
});
process.stdin.on('end',finish);
void open();
