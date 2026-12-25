import { McpServer } from '@modelcontextprotocol/sdk/server/mcp.js';
import { StdioServerTransport } from '@modelcontextprotocol/sdk/server/stdio.js';
import { z } from 'zod';
import {randomBytes,randomUUID} from 'node:crypto';
import { commandDescriptions } from './command-descriptions.js';
import { LiveRpcServer, type Target } from './live-rpc.js';

const target = z.object({sessionId:z.string().min(1).max(256),canvasId:z.string().min(1).max(256),connectionId:z.string().min(1).max(256)}).strict();
const shape = z.object({objectId:z.string().regex(/^[0-9a-f]{32}$/),kind:z.enum(['rectangle','ellipse','triangle','diamond','parallelogram']),
  bounds:z.object({x:z.number(),y:z.number(),width:z.number().positive(),height:z.number().positive()}).strict(),style:z.any().optional()}).strict();
const transform = z.object({objectIds:z.array(z.string().regex(/^[0-9a-f]{32}$/)).min(1).max(4096),matrix:z.tuple([z.number(),z.number(),z.number(),z.number(),z.number(),z.number()])}).strict();
const managed = z.object({managedId:z.string().regex(/^[0-9a-f]{32}$/),documentId:z.string().regex(/^[0-9a-f]{32}$/),version:z.string().regex(/^[1-9][0-9]{0,19}$/),sha256:z.string().regex(/^sha256:[0-9a-f]{64}$/)}).strict();
const objectFilter=z.object({objectId:z.string().regex(/^(?!0{32}$)[0-9a-f]{32}$/).optional(),parentId:z.string().regex(/^(?!0{32}$)[0-9a-f]{32}$/).nullable().optional(),kind:z.enum(['shape','image','vectorPath','text','vectorStroke','dabStroke','connector','sticky','group','section','table']).optional(),selected:z.boolean().optional()}).strict();
const intentId=z.string().regex(/^(?!0{32}$)[0-9a-f]{32}$/);
const text = (value: unknown) => ({content:[{type:'text' as const,text:JSON.stringify(value)}]});

export type LiveRpcPermission = 'read' | 'write' | 'revoke';
export type LiveRpcToolPolicy = {allow(target: Target, permission: LiveRpcPermission): boolean};

// Each MCP client supplies its own policy; a missing or throwing policy denies.
export function registerLiveRpcTools(server: McpServer, rpc: LiveRpcServer, policy: LiveRpcToolPolicy) {
  type Selection = {generation:string;selectionRevision:string;roots:string[];primary:string|null;groupScope:string|null;scopeEpoch?:string};
  type Subscription = {target:Target;state:Selection;busy:boolean};
  const subscriptions=new Map<string,Subscription>();
  type IntentGroup={sessionId:string;canvasId:string;internalId:string;scopeEpoch:string|null|undefined};
  const intentGroups=new Map<string,IntentGroup>();
  const parseSelection=(value:unknown):Selection=>{
    const s=value as Selection, id=(x:unknown):x is string=>typeof x==='string' && /^(?!0{32}$)[0-9a-f]{32}$/.test(x);
    const uint=(x:unknown):x is string=>typeof x==='string' && /^(0|[1-9][0-9]{0,19})$/.test(x) && BigInt(x)<=0xffffffffffffffffn;
    if(!s || typeof s!=='object' || !uint(s.generation) || !uint(s.selectionRevision) || !Array.isArray(s.roots) || s.roots.length>4096 ||
      !s.roots.every(id) || new Set(s.roots).size!==s.roots.length || (s.roots.length ? s.primary!==s.roots[0] : s.primary!==null) ||
      !(s.groupScope===null || id(s.groupScope)) || !(s.scopeEpoch===undefined || uint(s.scopeEpoch)))throw new Error('LIVE_AGENT_ERROR');
    return {generation:s.generation,selectionRevision:s.selectionRevision,roots:[...s.roots],primary:s.primary,groupScope:s.groupScope,...(s.scopeEpoch===undefined?{}:{scopeEpoch:s.scopeEpoch})};
  };
  const publicSelection=({scopeEpoch:_scopeEpoch,...state}:Selection)=>state;
  const allowed = (t: Target, permission: LiveRpcPermission): boolean => {
    try { return policy?.allow?.({...t}, permission) === true; } catch { return false; }
  };
  const checked = (t: Target, permission: LiveRpcPermission): Target => {
    let current: Target;
    try { current = rpc.select(t); } catch { throw new Error('LIVE_TARGET_UNAVAILABLE'); }
    if (!allowed(current, permission)) throw new Error('LIVE_TARGET_UNAVAILABLE');
    return current;
  };
  server.registerTool('live_targets',{description:commandDescriptions.live_targets,inputSchema:{}},async()=>text(rpc.targets().filter(t=>allowed(t,'read'))));
  server.registerTool('live_sessions',{description:'List currently registered sessions and canvases; names are untrusted display labels and capabilities are Agent declarations.',inputSchema:{}},async()=>text(rpc.sessions().map(s=>({...s,canvases:s.canvases.filter(c=>allowed(c.target,'read'))})).filter(s=>s.canvases.length)));
  server.registerTool('live_select',{description:'Validate and explicitly select the complete current target; pass the returned target to each operation.',inputSchema:{target}},async({target})=>text(checked(target,'read')));
  server.registerTool('live_revoke',{description:commandDescriptions.live_revoke,inputSchema:{target}},async({target})=>{rpc.revoke(checked(target,'revoke'));return text({revoked:true});});
  server.registerTool('live_read',{description:commandDescriptions.live_read,inputSchema:{target}},async({target})=>text(await rpc.call(checked(target,'read'),'scene.read')));
  server.registerTool('live_project_basis',{description:commandDescriptions.live_project_basis,inputSchema:{target}},async({target})=>text(await rpc.call(checked(target,'read'),'document.basis')));
  server.registerTool('live_objects',{description:commandDescriptions.live_objects,inputSchema:{target,filter:objectFilter.optional()}},async({target,filter})=>text(await rpc.call(checked(target,'read'),'document.query',{filter:filter??{}})));
  server.registerTool('live_selection_subscribe',{description:commandDescriptions.live_selection_subscribe,inputSchema:{target}},async({target})=>{
    if(subscriptions.size>=16)throw new Error('LIVE_LIMIT_EXCEEDED');
    const selected=checked(target,'read'),state=parseSelection(await rpc.call(selected,'document.selection'));
    checked(selected,'read');if(subscriptions.size>=16)throw new Error('LIVE_LIMIT_EXCEEDED');
    const subscription=randomUUID();subscriptions.set(subscription,{target:selected,state,busy:false});
    return text({subscription,type:'snapshot',state:publicSelection(state)});
  });
  server.registerTool('live_selection_poll',{description:commandDescriptions.live_selection_poll,inputSchema:{subscription:z.string().uuid()}},async({subscription})=>{
    const sub=subscriptions.get(subscription);if(!sub)throw new Error('LIVE_SUBSCRIPTION_UNAVAILABLE');
    if(sub.busy)throw new Error('LIVE_BUSY_NOT_DISPATCHED');sub.busy=true;
    try {
      const selected=checked(sub.target,'read'),next=parseSelection(await rpc.call(selected,'document.selection'));
      checked(selected,'read');if(subscriptions.get(subscription)!==sub)throw new Error('LIVE_SUBSCRIPTION_UNAVAILABLE');
      const previous=sub.state,from=BigInt(previous.selectionRevision),to=BigInt(next.selectionRevision);
      if(previous.scopeEpoch!==next.scopeEpoch)throw new Error('LIVE_SUBSCRIPTION_UNAVAILABLE');
      sub.state=next;
      if(to===from && JSON.stringify([previous.roots,previous.primary,previous.groupScope])===JSON.stringify([next.roots,next.primary,next.groupScope]))return text({type:'unchanged',state:publicSelection(next)});
      if(to!==from+1n)return text({type:'resync',reason:'gap',state:publicSelection(next)});
      return text({type:'delta',from:previous.selectionRevision,state:publicSelection(next),
        added:next.roots.filter(id=>!previous.roots.includes(id)),removed:previous.roots.filter(id=>!next.roots.includes(id))});
    } catch(error) {subscriptions.delete(subscription);throw error;}
    finally {sub.busy=false;}
  });
  server.registerTool('live_selection_unsubscribe',{description:commandDescriptions.live_selection_unsubscribe,inputSchema:{subscription:z.string().uuid()}},async({subscription})=>{
    if(!subscriptions.delete(subscription))throw new Error('LIVE_SUBSCRIPTION_UNAVAILABLE');return text({unsubscribed:true});
  });
  server.registerTool('live_project_create_shape',{description:commandDescriptions.live_project_create_shape,inputSchema:{target,basis:z.any(),shape}},async({target,basis,shape})=>text(await rpc.call(checked(target,'write'),'document.createShape',{basis,shape})));
  server.registerTool('live_project_transform',{description:commandDescriptions.live_project_transform,inputSchema:{target,basis:z.any(),transform}},async({target,basis,transform})=>text(await rpc.call(checked(target,'write'),'document.transform',{basis,transform})));
  const intentScope=async(t:Target)=>{
    const state=parseSelection(await rpc.call(checked(t,'read'),'document.selection'));
    checked(t,'read');return state.scopeEpoch??null;
  };
  const ownedIntent=async(t:Target,groupId:string,permission:LiveRpcPermission)=>{
    const selected=checked(t,permission),group=intentGroups.get(groupId);
    if(!group || group.scopeEpoch===undefined || group.sessionId!==selected.sessionId || group.canvasId!==selected.canvasId)
      throw new Error('LIVE_TARGET_UNAVAILABLE');
    if(await intentScope(selected)!==group.scopeEpoch) {intentGroups.delete(groupId);throw new Error('LIVE_TARGET_UNAVAILABLE');}
    checked(selected,permission);return {selected,group};
  };
  server.registerTool('live_intent_begin',{description:commandDescriptions.live_intent_begin,inputSchema:{target,basis:z.any(),groupId:intentId}},async({target,basis,groupId})=>{
    const selected=checked(target,'write');
    if(intentGroups.size>=16 || intentGroups.has(groupId))throw new Error('LIVE_LIMIT_EXCEEDED');
    const group:IntentGroup={sessionId:selected.sessionId,canvasId:selected.canvasId,internalId:randomBytes(16).toString('hex'),scopeEpoch:undefined};
    intentGroups.set(groupId,group);
    try {group.scopeEpoch=await intentScope(selected);} catch(error) {intentGroups.delete(groupId);throw error;}
    checked(selected,'write');
    return text(await rpc.call(selected,'document.intentBegin',{basis,groupId:group.internalId,scopeEpoch:group.scopeEpoch}));
  });
  server.registerTool('live_intent_read',{description:commandDescriptions.live_intent_read,inputSchema:{target,basis:z.any(),groupId:intentId}},async({target,basis,groupId})=>{
    const {selected,group}=await ownedIntent(target,groupId,'read');
    return text(await rpc.call(selected,'document.intentRead',{basis,groupId:group.internalId,scopeEpoch:group.scopeEpoch}));
  });
  server.registerTool('live_intent_finish',{description:commandDescriptions.live_intent_finish,inputSchema:{target,basis:z.any(),groupId:intentId}},async({target,basis,groupId})=>{
    const {selected,group}=await ownedIntent(target,groupId,'write');
    return text(await rpc.call(selected,'document.intentFinish',{basis,groupId:group.internalId,scopeEpoch:group.scopeEpoch}));
  });
  for(const [name,method] of [['live_intent_preview','document.intentPreview'],['live_intent_transform','document.intentTransform']] as const)
    server.registerTool(name,{description:commandDescriptions[name],inputSchema:{target,basis:z.any(),groupId:intentId,batchId:intentId,transform}},async({target,basis,groupId,batchId,transform})=>{
      const {selected,group}=await ownedIntent(target,groupId,'write');
      return text(await rpc.call(selected,method,{basis,groupId:group.internalId,batchId,transform,scopeEpoch:group.scopeEpoch}));
    });
  server.registerTool('live_intent_insert',{description:commandDescriptions.live_intent_insert,inputSchema:{target,basis:z.any(),groupId:intentId,batchId:intentId,objects:z.array(z.any()).min(1).max(4096)}},async({target,basis,groupId,batchId,objects})=>{
    const {selected,group}=await ownedIntent(target,groupId,'write');
    return text(await rpc.call(selected,'document.intentInsert',{basis,groupId:group.internalId,batchId,objects,scopeEpoch:group.scopeEpoch}));
  });
  server.registerTool('live_managed_info',{description:commandDescriptions.live_managed_info,inputSchema:{target}},async({target})=>text(await rpc.call(checked(target,'read'),'document.managedInfo')));
  server.registerTool('live_managed_save',{description:commandDescriptions.live_managed_save,inputSchema:{target,basis:z.any(),managed}},async({target,basis,managed})=>text(await rpc.call(checked(target,'write'),'document.managedSave',{basis,managed})));
  server.registerTool('live_import',{description:commandDescriptions.live_import,inputSchema:{target,basis:z.any(),scene:z.any()}},async({target,basis,scene})=>text(await rpc.call(checked(target,'write'),'scene.import',{basis,scene})));
  server.registerTool('live_patch',{description:commandDescriptions.live_patch,inputSchema:{target,basis:z.any(),changes:z.array(z.any()).max(4096)}},async({target,basis,changes})=>text(await rpc.call(checked(target,'write'),'scene.patch',{basis,changes})));
  server.registerTool('live_patch_atomic',{description:commandDescriptions.live_patch_atomic,inputSchema:{target,basis:z.any(),changes:z.array(z.any()).max(4096)}},async({target,basis,changes})=>text(await rpc.call(checked(target,'write'),'scene.patchAtomic',{basis,changes})));
  server.registerTool('live_screenshot',{description:commandDescriptions.live_screenshot,inputSchema:{target}},async({target})=>{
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
  const rpc = new LiveRpcServer(process.env.AXIOM_LIVE_TOKEN ?? '', new Set([origin.origin]), args.length === 5);
  const port = await rpc.listen(Number(args[1]));
  const server = new McpServer({name:'@mostorm/axiom-mcp-live',version:'0.7.0'});
  registerLiveRpcTools(server, rpc, {allow: () => true});
  const transport = new StdioServerTransport();
  transport.onclose = () => { void rpc.close(); };
  try { await server.connect(transport); } catch (error) { await rpc.close(); throw error; }
  console.error(`Axiom Live RPC listening on 127.0.0.1:${port}`);
}
