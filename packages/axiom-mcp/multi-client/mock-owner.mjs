// Test-only isolated owner. Production integration must inject the actual route.
import { McpServer } from '@modelcontextprotocol/sdk/server/mcp.js';
import { z } from 'zod';
import { randomUUID } from 'node:crypto';
import { appendFile, readFile } from 'node:fs/promises';
import path from 'node:path';
import { listenShared } from './ipc.mjs';

const target = {sessionId:'session',canvasId:'canvas',connectionId:randomUUID()};
const basis = {generation:randomUUID()};
const journal = path.join(process.argv[2], 'mock-writes');
const count = async () => { try { return (await readFile(journal,'utf8')).length; } catch (e) { if (e.code === 'ENOENT') return 0; throw e; } };
const result = value => ({content:[{type:'text',text:JSON.stringify(value)}]});
const shared = await listenShared({directory:process.argv[2],grants:[
  {token:process.env.TEST_READ_TOKEN,policy:'read'},
  {token:process.env.TEST_WRITE_TOKEN,policy:'write'},
], createSession: async (transport, policy) => {
  const server = new McpServer({name:'isolated-simulation',version:'1'});
  server.registerTool('live_targets',{inputSchema:{}},async()=>result([target]));
  server.registerTool('live_read',{inputSchema:{target:z.any()}},async({target:t})=>{
    if (JSON.stringify(t)!==JSON.stringify(target)) throw new Error('LIVE_TARGET_UNAVAILABLE');
    return result({basis,writes:await count()});
  });
  server.registerTool('live_patch',{inputSchema:{target:z.any(),basis:z.any(),changes:z.array(z.any())}},async({target:t,basis:b})=>{
    if (policy !== 'write') throw new Error('LIVE_ACCESS_DENIED');
    if (JSON.stringify(t)!==JSON.stringify(target)) throw new Error('LIVE_TARGET_UNAVAILABLE');
    if (JSON.stringify(b)!==JSON.stringify(basis)) throw new Error('LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
    await appendFile(journal,'x');
    if (process.env.TEST_HOLD_WRITE === '1') { process.stdout.write('write-admitted\n'); await new Promise(()=>{}); }
    return result({writes:await count()});
  });
  await server.connect(transport);
}});
process.stdout.write('ready\n');
process.on('SIGTERM', async () => { await shared.close(); process.exit(0); });
