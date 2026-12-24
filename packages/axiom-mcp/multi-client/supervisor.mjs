#!/usr/bin/env node
import { fork } from 'node:child_process';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';

const args=process.argv.slice(2);
if (args.length !== 3) throw new Error('Usage: supervisor <private-directory> <port> <origin>');
const ownerPath=fileURLToPath(new URL('./owner-cli.mjs',import.meta.url));
const maxRestarts=5;
let owner, stopping=false, ready=false, restarts=0, timer;
const emit=value=>process.stdout.write(JSON.stringify(value)+'\n');
const finish = async () => {
  if (stopping) return; stopping=true; clearTimeout(timer);
  if (owner && owner.exitCode === null && owner.signalCode === null) {
    const child=owner;
    await new Promise(resolve=>{
      const deadline=setTimeout(()=>child.kill('SIGKILL'),2000);
      child.once('exit',()=>{clearTimeout(deadline);resolve();});
      child.kill('SIGTERM');
    });
  }
  emit({type:'stopped'}); process.exit(0);
};
function launch() {
  if(stopping)return;
  ready=false;
  const child=fork(ownerPath,args,{env:{...process.env,AXIOM_SUPERVISED_FENCED:restarts?'1':'0'},stdio:['ignore','ignore','pipe','ipc']});
  owner=child;
  child.stderr.on('data',data=>process.stderr.write(data));
  child.on('error',()=>{});
  child.on('message',message=>{
    if(child!==owner || stopping)return;
    if(message?.type==='ready') { ready=true; emit({type:'ready',pid:child.pid,port:message.port,restarted:restarts>0}); }
    else if(message?.type==='authorized' || message?.type==='authorization-denied') emit(message);
  });
  child.once('exit',(code,signal)=>{
    if(stopping || child!==owner)return;
    ready=false; owner=undefined;
    if(code===0 && !signal) { void finish(); return; }
    if(restarts>=maxRestarts) { emit({type:'restart-exhausted'}); void finish(); return; }
    const delay=Math.min(100 * 2**restarts,1600); restarts++;
    emit({type:'restarting',attempt:restarts,delayMs:delay});
    timer=setTimeout(launch,delay);
  });
}
const lines=createInterface({input:process.stdin,crlfDelay:Infinity});
lines.on('line',line=>{
  let message;
  try { if(Buffer.byteLength(line)>4096)throw new Error(); message=JSON.parse(line); } catch { emit({type:'invalid-control'}); return; }
  if(message?.type==='shutdown' && Object.keys(message).length===1) { void finish(); return; }
  if(message?.type!=='authorize' || typeof message.sessionId!=='string' || typeof message.canvasId!=='string' || typeof message.requestId!=='string' || Object.keys(message).sort().join(',')!=='canvasId,requestId,sessionId,type') { emit({type:'invalid-control'}); return; }
  if(!ready || !owner?.connected) { emit({type:'authorization-unavailable',requestId:message.requestId}); return; }
  owner.send(message);
});
lines.on('close',()=>{void finish();});
for(const signal of ['SIGTERM','SIGINT']) process.once(signal,()=>{void finish();});
launch();
