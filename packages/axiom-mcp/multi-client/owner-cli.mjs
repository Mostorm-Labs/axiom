#!/usr/bin/env node
import { createWriteGate, startSharedOwner } from './owner.mjs';

// Secrets and grants are provided out of band through the owner's environment.
const [directory, portText, originText] = process.argv.slice(2);
if (process.argv.length !== 5 || !/^\d{1,5}$/.test(portText ?? '') || !process.env.AXIOM_SHARED_GRANTS) throw new Error('IPC_CONFIG_INVALID');
let origin, grants;
try { origin = new URL(originText); grants = JSON.parse(process.env.AXIOM_SHARED_GRANTS); } catch { throw new Error('IPC_CONFIG_INVALID'); }
if (!['http:','https:'].includes(origin.protocol) || origin.origin !== originText || origin.username || origin.password) throw new Error('LIVE_ORIGIN_INVALID');
const { LiveRpcServer, registerLiveRpcTools } = await import('@mostorm/axiom-mcp');
const rpc = new LiveRpcServer(process.env.AXIOM_LIVE_TOKEN ?? '',new Set([origin.origin]));
const supervised = typeof process.send === 'function';
const writeGate = supervised ? createWriteGate(process.env.AXIOM_SUPERVISED_FENCED === '1') : undefined;
const mayAuthorize = target => grants.some(g => g.targets.some(t => t.sessionId === target.sessionId && t.canvasId === target.canvasId));
let shared;
try {
  shared = await startSharedOwner({directory,grants,rpc,registerTools:registerLiveRpcTools,writeGate});
  const port = await rpc.listen(Number(portText));
  console.error(`Axiom shared Live RPC listening on 127.0.0.1:${port}`);
  if (supervised) process.send({type:'ready',port});
} catch (error) { await shared?.close(); await rpc.close(); throw error; }
let stopping=false;
const shutdown=async()=>{ if(stopping)return; stopping=true; await shared.close(); await rpc.close(); process.exit(0); };
for (const signal of ['SIGTERM','SIGINT']) process.once(signal,shutdown);
if (supervised) {
  process.on('disconnect',shutdown);
  process.on('message',message=>{
    if (message?.type !== 'authorize' || typeof message.sessionId !== 'string' || typeof message.canvasId !== 'string') return;
    if (!mayAuthorize(message)) { process.send?.({type:'authorization-denied',requestId:message.requestId}); return; }
    writeGate.authorize(message);
    process.send?.({type:'authorized',requestId:message.requestId,sessionId:message.sessionId,canvasId:message.canvasId});
  });
}
