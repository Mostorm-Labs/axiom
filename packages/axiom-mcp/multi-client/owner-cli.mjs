#!/usr/bin/env node
import { startSharedOwner } from './owner.mjs';

// Secrets and grants are provided out of band through the owner's environment.
const [directory, portText, originText] = process.argv.slice(2);
if (process.argv.length !== 5 || !/^\d{1,5}$/.test(portText ?? '') || !process.env.AXIOM_SHARED_GRANTS) throw new Error('IPC_CONFIG_INVALID');
let origin, grants;
try { origin = new URL(originText); grants = JSON.parse(process.env.AXIOM_SHARED_GRANTS); } catch { throw new Error('IPC_CONFIG_INVALID'); }
if (!['http:','https:'].includes(origin.protocol) || origin.origin !== originText || origin.username || origin.password) throw new Error('LIVE_ORIGIN_INVALID');
const { LiveRpcServer } = await import('../dist/live-rpc.js');
const { registerLiveRpcTools } = await import('../dist/live-stdio.js');
const rpc = new LiveRpcServer(process.env.AXIOM_LIVE_TOKEN ?? '',new Set([origin.origin]));
let shared;
try {
  shared = await startSharedOwner({directory,grants,rpc,registerTools:registerLiveRpcTools});
  const port = await rpc.listen(Number(portText));
  console.error(`Axiom shared Live RPC listening on 127.0.0.1:${port}`);
} catch (error) { await shared?.close(); await rpc.close(); throw error; }
for (const signal of ['SIGTERM','SIGINT']) process.once(signal,async()=>{ await shared.close(); await rpc.close(); process.exit(0); });
