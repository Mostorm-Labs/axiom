// Integration fixture: the existing P0 LiveRpcServer owns the Agent connection.
import { z } from 'zod';
import { startSharedOwner } from './owner.mjs';

const { LiveRpcServer } = await import(process.env.TEST_RPC_MODULE);
const rpc = new LiveRpcServer(process.env.TEST_AGENT_TOKEN,new Set(['http://localhost:5173']));
const port = await rpc.listen(0);
const result = value => ({content:[{type:'text',text:JSON.stringify(value)}]});
let shared;
try {
  const simulatedRegister = (server, route, policy) => {
    const allowed = (target,permission) => {
      if (!policy.allow(target,permission)) throw new Error('LIVE_TARGET_UNAVAILABLE');
      return target;
    };
    server.registerTool('live_targets',{inputSchema:{}},async()=>result(route.targets().filter(t=>policy.allow(t,'read'))));
    if (typeof rpc.sessions === 'function') {
      server.registerTool('live_sessions',{inputSchema:{}},async()=>result(rpc.sessions().map(s=>({...s,canvases:s.canvases.filter(c=>policy.allow(c.target,'read'))})).filter(s=>s.canvases.length)));
      server.registerTool('live_select',{inputSchema:{target:z.any()}},async({target})=>result(rpc.select(allowed(target,'read'))));
    }
    server.registerTool('live_read',{inputSchema:{target:z.any()}},async({target})=>result(await rpc.call(allowed(target,'read'),'scene.read')));
    server.registerTool('live_patch',{inputSchema:{target:z.any(),basis:z.any(),changes:z.array(z.any())}},async({target,basis,changes})=>{
      return result(await rpc.call(allowed(target,'write'),'scene.patch',{basis,changes}));
    });
  };
  const registerTools = process.env.TEST_TOOLS_MODULE ? (await import(process.env.TEST_TOOLS_MODULE)).registerLiveRpcTools : simulatedRegister;
  shared = await startSharedOwner({directory:process.argv[2],rpc,registerTools,grants:[
    {token:process.env.TEST_READ_TOKEN,targets:[{sessionId:'session',canvasId:'canvas',permissions:['read']}]},
    {token:process.env.TEST_WRITE_TOKEN,targets:[{sessionId:'session',canvasId:'canvas',permissions:['read','write']}]},
  ]});
} catch (error) { await rpc.close(); throw error; }
process.stdout.write(`ready:${port}\n`);
process.on('SIGTERM', async () => { await shared.close(); await rpc.close(); process.exit(0); });
