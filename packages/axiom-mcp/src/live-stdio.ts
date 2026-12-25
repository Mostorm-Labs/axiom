import { McpServer } from '@modelcontextprotocol/sdk/server/mcp.js';
import { StdioServerTransport } from '@modelcontextprotocol/sdk/server/stdio.js';
import { z } from 'zod';
import { LiveRpcServer, type Target } from './live-rpc.js';

const target = z.object({sessionId:z.string().min(1).max(256),canvasId:z.string().min(1).max(256),connectionId:z.string().min(1).max(256)}).strict();
const shape = z.object({objectId:z.string().regex(/^[0-9a-f]{32}$/),kind:z.enum(['rectangle','ellipse','triangle','diamond','parallelogram']),
  bounds:z.object({x:z.number(),y:z.number(),width:z.number().positive(),height:z.number().positive()}).strict(),style:z.any().optional()}).strict();
const transform = z.object({objectIds:z.array(z.string().regex(/^[0-9a-f]{32}$/)).min(1).max(4096),matrix:z.tuple([z.number(),z.number(),z.number(),z.number(),z.number(),z.number()])}).strict();
const managed = z.object({managedId:z.string().regex(/^[0-9a-f]{32}$/),documentId:z.string().regex(/^[0-9a-f]{32}$/),version:z.string().regex(/^[1-9][0-9]{0,19}$/),sha256:z.string().regex(/^sha256:[0-9a-f]{64}$/)}).strict();
const text = (value: unknown) => ({content:[{type:'text' as const,text:JSON.stringify(value)}]});

export type LiveRpcPermission = 'read' | 'write' | 'revoke';
export type LiveRpcToolPolicy = {allow(target: Target, permission: LiveRpcPermission): boolean};

// Each MCP client supplies its own policy; a missing or throwing policy denies.
export function registerLiveRpcTools(server: McpServer, rpc: LiveRpcServer, policy: LiveRpcToolPolicy) {
  const allowed = (t: Target, permission: LiveRpcPermission): boolean => {
    try { return policy?.allow?.({...t}, permission) === true; } catch { return false; }
  };
  const checked = (t: Target, permission: LiveRpcPermission): Target => {
    let current: Target;
    try { current = rpc.select(t); } catch { throw new Error('LIVE_TARGET_UNAVAILABLE'); }
    if (!allowed(current, permission)) throw new Error('LIVE_TARGET_UNAVAILABLE');
    return current;
  };
  server.registerTool('live_targets',{description:'List explicitly registered local targets and their current connection IDs.',inputSchema:{}},async()=>text(rpc.targets().filter(t=>allowed(t,'read'))));
  server.registerTool('live_sessions',{description:'List currently registered sessions and canvases; names are untrusted display labels and capabilities are Agent declarations.',inputSchema:{}},async()=>text(rpc.sessions().map(s=>({...s,canvases:s.canvases.filter(c=>allowed(c.target,'read'))})).filter(s=>s.canvases.length)));
  server.registerTool('live_select',{description:'Validate and explicitly select the complete current target; pass the returned target to each operation.',inputSchema:{target}},async({target})=>text(checked(target,'read')));
  server.registerTool('live_revoke',{description:'Revoke this target until the server is restarted. In-flight writes can have unknown outcomes.',inputSchema:{target}},async({target})=>{rpc.revoke(checked(target,'revoke'));return text({revoked:true});});
  server.registerTool('live_read',{description:'Read the selected live canvas and its complete SDK basis.',inputSchema:{target}},async({target})=>text(await rpc.call(checked(target,'read'),'scene.read')));
  server.registerTool('live_project_basis',{description:'Read a complete basis without reducing the document to Scene JSON.',inputSchema:{target}},async({target})=>text(await rpc.call(checked(target,'read'),'document.basis')));
  server.registerTool('live_project_create_shape',{description:'Create a shape in the complete document with a fresh project basis and explicit object ID.',inputSchema:{target,basis:z.any(),shape}},async({target,basis,shape})=>text(await rpc.call(checked(target,'write'),'document.createShape',{basis,shape})));
  server.registerTool('live_project_transform',{description:'Transform existing objects in the complete document with a fresh project basis.',inputSchema:{target,basis:z.any(),transform}},async({target,basis,transform})=>text(await rpc.call(checked(target,'write'),'document.transform',{basis,transform})));
  server.registerTool('live_managed_info',{description:'Read the managed project identity and expected saved version; no lease is exposed.',inputSchema:{target}},async({target})=>text(await rpc.call(checked(target,'read'),'document.managedInfo')));
  server.registerTool('live_managed_save',{description:'Save an explicitly managed project with a fresh basis and expected managed version.',inputSchema:{target,basis:z.any(),managed}},async({target,basis,managed})=>text(await rpc.call(checked(target,'write'),'document.managedSave',{basis,managed})));
  server.registerTool('live_import',{description:'Import with a fresh SDK basis. Inspect partial results and unknown outcomes before retrying.',inputSchema:{target,basis:z.any(),scene:z.any()}},async({target,basis,scene})=>text(await rpc.call(checked(target,'write'),'scene.import',{basis,scene})));
  server.registerTool('live_patch',{description:'Patch with a fresh SDK basis. Changes use {action:"add",after}, {action:"update",before,after}, or {action:"remove",before}. Inspect partial results and unknown outcomes before retrying.',inputSchema:{target,basis:z.any(),changes:z.array(z.any()).max(4096)}},async({target,basis,changes})=>text(await rpc.call(checked(target,'write'),'scene.patch',{basis,changes})));
  server.registerTool('live_patch_atomic',{description:'Atomically add editable shapes when the selected Agent advertises scene.patchAtomic. Each patch is {action:"add",after:{id,kind:"shape",shape,width,height,transform,style}}. Use nonzero 32-digit lowercase hex IDs, translation transforms [1,0,0,1,x,y], and RGBA channels in 0–1. Read a fresh basis before each call.',inputSchema:{target,basis:z.any(),changes:z.array(z.any()).max(4096)}},async({target,basis,changes})=>text(await rpc.call(checked(target,'write'),'scene.patchAtomic',{basis,changes})));
  server.registerTool('live_screenshot',{description:'Read a PNG; this is not a durability or presentation acknowledgement.',inputSchema:{target}},async({target})=>{
    const image=await rpc.call(checked(target,'read'),'scene.screenshot');
    if (!image || image.mimeType !== 'image/png' || typeof image.data !== 'string' || image.data.length > Math.ceil(8*1024*1024/3)*4 || !/^(?:[A-Za-z0-9+/]{4})*(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?$/.test(image.data) || Buffer.byteLength(image.data,'base64') > 8*1024*1024 || !Number.isSafeInteger(image.width) || image.width <= 0 || !Number.isSafeInteger(image.height) || image.height <= 0 || typeof image.generation !== 'string') throw new Error('LIVE_SCREENSHOT_INVALID');
    return {content:[{type:'image' as const,mimeType:'image/png',data:image.data},{type:'text' as const,text:JSON.stringify({width:image.width,height:image.height,generation:image.generation})}]};
  });
}

export async function startLiveStdio(args: string[]) {
  if ((args.length !== 4 && args.length !== 5) || args[0] !== '--live-port' || args[2] !== '--live-origin' ||
      (args.length === 5 && args[4] !== '--live-read-only') || !/^\d{1,5}$/.test(args[1])) throw new Error('Usage: --live-port <port> --live-origin <exact origin> [--live-read-only]');
  let origin: URL;
  try { origin = new URL(args[3]); } catch { throw new Error('LIVE_ORIGIN_INVALID'); }
  if (!['http:', 'https:'].includes(origin.protocol) || origin.origin !== args[3] || origin.username || origin.password) throw new Error('LIVE_ORIGIN_INVALID');
  const rnw = process.env.AXIOM_RNW_LIVE_PROOF === '1';
  const token = process.env.AXIOM_LIVE_TOKEN ?? '';
  if (rnw && (origin.origin !== 'http://axiom-rnw.invalid' || !/^[a-f0-9]{64}$/.test(token))) throw new Error('LIVE_CONFIG_INVALID');
  const rpc = new LiveRpcServer(token, new Set([origin.origin]), args.length === 5, undefined, rnw);
  const port = await rpc.listen(Number(args[1]));
  const server = new McpServer({name:'@mostorm/axiom-mcp-live',version:'0.6.1'});
  registerLiveRpcTools(server, rpc, {allow: () => true});
  const transport = new StdioServerTransport();
  transport.onclose = () => { void rpc.close(); };
  try { await server.connect(transport); } catch (error) { await rpc.close(); throw error; }
  console.error(`Axiom Live RPC listening on 127.0.0.1:${port}`);
}
