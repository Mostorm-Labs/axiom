import { McpServer } from '@modelcontextprotocol/sdk/server/mcp.js';
import { StdioServerTransport } from '@modelcontextprotocol/sdk/server/stdio.js';
import { z } from 'zod';
import { LiveRpcServer } from './live-rpc.js';

const target = z.object({sessionId:z.string().min(1).max(256),canvasId:z.string().min(1).max(256),connectionId:z.string().min(1).max(256)}).strict();
const text = (value: unknown) => ({content:[{type:'text' as const,text:JSON.stringify(value)}]});

export async function startLiveStdio(args: string[]) {
  if ((args.length !== 4 && args.length !== 5) || args[0] !== '--live-port' || args[2] !== '--live-origin' ||
      (args.length === 5 && args[4] !== '--live-read-only') || !/^\d{1,5}$/.test(args[1])) throw new Error('Usage: --live-port <port> --live-origin <exact origin> [--live-read-only]');
  let origin: URL;
  try { origin = new URL(args[3]); } catch { throw new Error('LIVE_ORIGIN_INVALID'); }
  if (!['http:', 'https:'].includes(origin.protocol) || origin.origin !== args[3] || origin.username || origin.password) throw new Error('LIVE_ORIGIN_INVALID');
  const rpc = new LiveRpcServer(process.env.AXIOM_LIVE_TOKEN ?? '', new Set([origin.origin]), args.length === 5);
  const port = await rpc.listen(Number(args[1]));
  const server = new McpServer({name:'@mostorm/axiom-mcp-live',version:'0.3.0'});
  server.registerTool('live_targets',{description:'List explicitly registered local targets and their current connection IDs.',inputSchema:{}},async()=>text(rpc.targets()));
  server.registerTool('live_sessions',{description:'List currently registered sessions and canvases; names are untrusted display labels and capabilities are Agent declarations.',inputSchema:{}},async()=>text(rpc.sessions()));
  server.registerTool('live_select',{description:'Validate and explicitly select the complete current target; pass the returned target to each operation.',inputSchema:{target}},async({target})=>text(rpc.select(target)));
  server.registerTool('live_revoke',{description:'Revoke this target until the server is restarted. In-flight writes can have unknown outcomes.',inputSchema:{target}},async({target})=>{rpc.revoke(target);return text({revoked:true});});
  server.registerTool('live_read',{description:'Read the selected live canvas and its complete SDK basis.',inputSchema:{target}},async({target})=>text(await rpc.call(target,'scene.read')));
  server.registerTool('live_import',{description:'Import with a fresh SDK basis. Inspect partial results and unknown outcomes before retrying.',inputSchema:{target,basis:z.any(),scene:z.any()}},async({target,basis,scene})=>text(await rpc.call(target,'scene.import',{basis,scene})));
  server.registerTool('live_patch',{description:'Patch with a fresh SDK basis. Inspect partial results and unknown outcomes before retrying.',inputSchema:{target,basis:z.any(),changes:z.array(z.any()).max(4096)}},async({target,basis,changes})=>text(await rpc.call(target,'scene.patch',{basis,changes})));
  server.registerTool('live_patch_atomic',{description:'Request atomic patch only if the selected Agent advertises scene.patchAtomic.',inputSchema:{target,basis:z.any(),changes:z.array(z.any()).max(4096)}},async({target,basis,changes})=>text(await rpc.call(target,'scene.patchAtomic',{basis,changes})));
  server.registerTool('live_screenshot',{description:'Read a PNG; this is not a durability or presentation acknowledgement.',inputSchema:{target}},async({target})=>{
    const image=await rpc.call(target,'scene.screenshot');
    if (!image || image.mimeType !== 'image/png' || typeof image.data !== 'string' || image.data.length > Math.ceil(8*1024*1024/3)*4 || !/^(?:[A-Za-z0-9+/]{4})*(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?$/.test(image.data) || Buffer.byteLength(image.data,'base64') > 8*1024*1024 || !Number.isSafeInteger(image.width) || image.width <= 0 || !Number.isSafeInteger(image.height) || image.height <= 0 || typeof image.generation !== 'string') throw new Error('LIVE_SCREENSHOT_INVALID');
    return {content:[{type:'image' as const,mimeType:'image/png',data:image.data},{type:'text' as const,text:JSON.stringify({width:image.width,height:image.height,generation:image.generation})}]};
  });
  const transport = new StdioServerTransport();
  transport.onclose = () => { void rpc.close(); };
  try { await server.connect(transport); } catch (error) { await rpc.close(); throw error; }
  console.error(`Axiom Live RPC listening on 127.0.0.1:${port}`);
}
