import {createServer, type IncomingMessage, type ServerResponse} from 'node:http';
import {createServer as createHttpsServer} from 'node:https';
import {randomBytes, randomUUID, timingSafeEqual} from 'node:crypto';
import {isDeepStrictEqual} from 'node:util';
import {WebSocket, WebSocketServer} from 'ws';
import {McpServer} from '@modelcontextprotocol/sdk/server/mcp.js';
import {StreamableHTTPServerTransport} from '@modelcontextprotocol/sdk/server/streamableHttp.js';
import {isInitializeRequest} from '@modelcontextprotocol/sdk/types.js';
import {LiveRpcServer, type Target} from './live-rpc.js';
import {registerLiveRpcTools, type LiveRpcPermission} from './live-stdio.js';

type Permission = 'read' | 'write' | 'revoke';
type Grant = {sessionId:string; canvasId:string; permissions:Permission[]};
export type GatewayBrowserGrant = Grant & {token:string; peerId:string};
export type GatewayClientGrant = {token:string; targets:Grant[]};
type GatewayOptions = {origin:string; browsers:GatewayBrowserGrant[]; clients:GatewayClientGrant[]; port?:number};
export type SecureGatewayOptions = GatewayOptions & {host:string; publicHostname:string; tls:{key:string|Buffer; cert:string|Buffer}};
type BrowserContext = {peerId:string; socket:WebSocket; grant:GatewayBrowserGrant; active:boolean};
type Session = {transport:StreamableHTTPServerTransport; server:McpServer; grant:GatewayClientGrant; active:boolean; reads:Map<string,unknown>; lastActive:number; open:number; responses:Set<ServerResponse>};
const key = (target: Target) => JSON.stringify([target.sessionId,target.canvasId,target.connectionId]);
const validId = (value: unknown): value is string => typeof value === 'string' && value.length > 0 && value.length <= 256;
const matches = (a:string,b:string) => {const x=Buffer.from(a),y=Buffer.from(b);return x.length === y.length && timingSafeEqual(x,y);};
const fail = (code:string): never => {throw new Error(code);};
const write = (method:string) => ['scene.import','scene.patch','scene.patchAtomic','document.createShape','document.transform','document.managedSave','document.intentBegin','document.intentFinish','document.intentPreview','document.intentTransform','document.intentInsert'].includes(method);
const needsBasis = (method:string) => write(method) || method==='document.intentRead';
const has = (grants:Grant[],target:Pick<Target,'sessionId'|'canvasId'>,permission:Permission) =>
  grants.some(g=>g.sessionId===target.sessionId && g.canvasId===target.canvasId && g.permissions.includes(permission));

/** Explicit loopback-only gateway; its owner supplies, retains, and revokes grants. */
export async function startLoopbackGateway(options:{origin:string; browsers:GatewayBrowserGrant[]; clients:GatewayClientGrant[]; port?:number}) {
  return startGateway(options);
}

/** Explicit TLS listener. Provisioning, DNS and protecting host grants remain the host's responsibility. */
export async function startSecureGateway(options:SecureGatewayOptions) {
  return startGateway(options,options);
}

async function startGateway(options:GatewayOptions,secure?:SecureGatewayOptions) {
  let origin:URL;
  try { origin=new URL(options.origin); } catch { return fail('GATEWAY_CONFIG_INVALID'); }
  if (!['http:','https:'].includes(origin.protocol) || origin.origin!==options.origin || origin.username || origin.password ||
      !Array.isArray(options.browsers) || !Array.isArray(options.clients) || !options.browsers.length || !options.clients.length ||
      options.browsers.length>16 || options.clients.length>32) return fail('GATEWAY_CONFIG_INVALID');
  if (secure) {
    let hostname:URL;
    try {hostname=new URL(`https://${secure.publicHostname}`);} catch {return fail('GATEWAY_CONFIG_INVALID');}
    if (!validId(secure.host) || !validId(secure.publicHostname) || hostname.hostname!==secure.publicHostname || hostname.port || hostname.pathname!=='/' || hostname.username || hostname.password || hostname.search || hostname.hash ||
        !secure.tls || !secure.tls.key || !secure.tls.cert ||
        (origin.protocol!=='https:' && !(origin.protocol==='http:' && ['localhost','127.0.0.1'].includes(origin.hostname)))) return fail('GATEWAY_CONFIG_INVALID');
  }
  const checkGrant = (g:Grant) => g && validId(g.sessionId) && validId(g.canvasId) && Array.isArray(g.permissions) &&
    g.permissions.length>0 && g.permissions.every(p=>['read','write','revoke'].includes(p));
  const credentials = [...options.browsers.map(g=>g.token),...options.clients.map(g=>g.token)];
  if (credentials.some(t=>typeof t!=='string' || t.length<32 || t.length>256 || !/^[A-Za-z0-9._~+\/-]+=*$/.test(t)) || new Set(credentials).size!==credentials.length ||
      options.browsers.some(g=>!checkGrant(g) || !g.permissions.includes('read') || !validId(g.peerId)) ||
      new Set(options.browsers.map(g=>JSON.stringify([g.sessionId,g.canvasId]))).size!==options.browsers.length ||
      options.clients.some(g=>!Array.isArray(g.targets) || !g.targets.length || g.targets.length>128 || !g.targets.every(checkGrant))) return fail('GATEWAY_CONFIG_INVALID');
  // Caller mutation cannot silently broaden a grant. Revocation is explicit below.
  const browsers=structuredClone(options.browsers), clients=structuredClone(options.clients);
  const allowedOrigin=origin.origin,bindHost=secure?.host ?? '127.0.0.1',publicHostname=secure?.publicHostname ?? '127.0.0.1';
  const contexts=new Map<object,BrowserContext>(), sessions=new Map<string,Session>(), allSessions=new Set<Session>();
  const rpc=new LiveRpcServer(randomBytes(32).toString('hex'),new Set([allowedOrigin]));
  const adapter=rpc.enableTrustedTransport({
    resolve:h=>{const c=contexts.get(h);return c?.active ? {peerId:c.peerId,socket:c.socket} : null;},
    isLive:h=>contexts.get(h)?.active===true,
    authorize:(h,target,action)=>{const c=contexts.get(h);return !!c?.active && (action==='register' ? has([c.grant],target,'read') : has([c.grant],target,action));},
  });
  const wsServer=new WebSocketServer({noServer:true,maxPayload:12*1024*1024,perMessageDeflate:false});
  let stopped=false, address='';
  const reply = (res:ServerResponse,status:number) => {res.writeHead(status,{'content-type':'application/json','cache-control':'no-store'});res.end(JSON.stringify({jsonrpc:'2.0',error:{code:-32000,message:'Request rejected'},id:null}));};
  const handler=(req:IncomingMessage,res:ServerResponse)=>{void handle(req,res).catch(()=>{if(!res.headersSent) reply(res,500);else res.destroy();});};
  const http=secure ? createHttpsServer({key:secure.tls.key,cert:secure.tls.cert,minVersion:'TLSv1.2'},handler) : createServer(handler);
  http.requestTimeout=15000;http.headersTimeout=10000;
  const validHost=(req:IncomingMessage) => req.headers.host===address;
  const validOrigin=(req:IncomingMessage) => req.headers.origin===undefined || req.headers.origin===allowedOrigin;
  const findClient=(req:IncomingMessage) => {
    const match=/^Bearer ([\x21-\x7e]+)$/.exec(req.headers.authorization ?? '');
    return match ? clients.find(c=>matches(c.token,match[1])) : undefined;
  };
  const allowed=(s:Session,t:Target,p:LiveRpcPermission) => s.active && clients.includes(s.grant) && has(s.grant.targets,t,p);
  const createSession=async(grant:GatewayClientGrant) => {
    const server=new McpServer({name:'@mostorm/axiom-mcp-gateway',version:'0.7.0'});
    let s:Session;
    const transport=new StreamableHTTPServerTransport({sessionIdGenerator:()=>randomUUID(),enableJsonResponse:true,
      onsessioninitialized:id=>{if(s.active) sessions.set(id,s);}});
    s={transport,server,grant,active:true,reads:new Map(),lastActive:Date.now(),open:0,responses:new Set()}; allSessions.add(s);
    const route={
      targets:()=>rpc.targets(),sessions:()=>rpc.sessions(),select:(t:Target)=>rpc.select(t),revoke:(t:Target)=>rpc.revoke(t),
      call:async(t:Target,method:string,args:Record<string,unknown>={})=>{
        const permission=write(method)?'write':'read';
        if (!allowed(s,t,permission)) return fail('LIVE_TARGET_UNAVAILABLE');
        const k=key(t);
        if (needsBasis(method)) {
          const read=s.reads.get(k) as {kind:string;basis:unknown}|undefined;s.reads.delete(k);
          if (read===undefined || read.kind!==(method.startsWith('document.')?'document.basis':'scene.read')) return fail('LIVE_READ_REQUIRED_NOT_DISPATCHED');
          if (!isDeepStrictEqual(read.basis,args.basis)) return fail('LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
        } else if (method==='scene.read' || method==='document.basis') s.reads.delete(k);
        const value=await rpc.call(t,method,args);
        if (!allowed(s,t,permission)) return fail(write(method)?'LIVE_WRITE_OUTCOME_UNKNOWN':'LIVE_TARGET_UNAVAILABLE');
        if((method==='scene.read' || method==='document.basis') && value?.basis) {
          for(const existing of s.reads.keys()) {const pair=JSON.parse(existing);if(pair[0]===t.sessionId && pair[1]===t.canvasId) s.reads.delete(existing);}
          if(s.reads.size>=16) s.reads.delete(s.reads.keys().next().value!);
          s.reads.set(k,{kind:method,basis:structuredClone(value.basis)});
        }
        return value;
      },
    };
    registerLiveRpcTools(server,route as unknown as LiveRpcServer,{allow:(t,p)=>allowed(s,t,p)});
    await server.connect(transport);
    const onclose=transport.onclose;
    transport.onclose=()=>{s.active=false;s.reads.clear();allSessions.delete(s);if(transport.sessionId) sessions.delete(transport.sessionId);onclose?.();};
    return s;
  };
  async function body(req:IncomingMessage):Promise<unknown> {
    const chunks:Buffer[]=[];let length=0;
    for await (const part of req) {const chunk=Buffer.from(part);length+=chunk.length;if(length>12*1024*1024) throw Error('too large');chunks.push(chunk);}
    return JSON.parse(Buffer.concat(chunks).toString('utf8'));
  }
  async function handle(req:IncomingMessage,res:ServerResponse) {
    if(stopped || !validHost(req) || !validOrigin(req)) return reply(res,403);
    if(req.url!=='/mcp') return reply(res,404);
    const grant=findClient(req);if(!grant) return reply(res,401);
    if(!['POST','GET','DELETE'].includes(req.method??'')) return reply(res,405);
    let parsed:unknown;
    if(req.method==='POST') {try {parsed=await body(req);} catch {return reply(res,400);}}
    const id=req.headers['mcp-session-id'];
    if(Array.isArray(id)) return reply(res,400);
    let session=id?sessions.get(id):undefined;
    if(id && (!session || session.grant!==grant || !session.active)) return reply(res,404);
    if(!id) {
      if(req.method!=='POST' || !isInitializeRequest(parsed) || allSessions.size>=32) return reply(res,400);
      session=await createSession(grant);
    }
    if(!session || !session.active || !clients.includes(grant)) return reply(res,401);
    session.lastActive=Date.now();session.open++;session.responses.add(res);
    const tracked=session;res.once('close',()=>{tracked.open--;tracked.responses.delete(res);tracked.lastActive=Date.now();});
    try {await session.transport.handleRequest(req,res,parsed);}
    finally {if(!id && !session.transport.sessionId) await closeSession(session);}
  }
  http.on('upgrade',(req,socket,head)=>{
    if(stopped || !validHost(req) || req.headers.origin!==allowedOrigin || req.url!=='/agent' || wsServer.clients.size>=16) {socket.write('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');socket.destroy();return;}
    wsServer.handleUpgrade(req,socket,head,ws=>{
      const timer=setTimeout(()=>ws.terminate(),5000);ws.on('error',()=>{});ws.once('close',()=>clearTimeout(timer));
      ws.once('message',(data,binary)=>{
        clearTimeout(timer);let m:any;
        try {const size=Array.isArray(data)?data.reduce((n,p)=>n+p.byteLength,0):data.byteLength;if(binary || size>4096) throw 0;m=JSON.parse(data.toString());} catch {ws.terminate();return;}
        const token=m?.params?.token;
        const grant=typeof token==='string' ? browsers.find(g=>matches(g.token,token)) : undefined;
        if(!grant || m?.jsonrpc!=='2.0' || m.id!=='authenticate' || m.method!=='session.authenticate' || Object.keys(m).sort().join(',')!=='id,jsonrpc,method,params' || Object.keys(m.params).join(',')!=='token') {ws.terminate();return;}
        const handle={}, context:BrowserContext={peerId:grant.peerId,socket:ws,grant,active:true};contexts.set(handle,context);
        ws.once('close',()=>{context.active=false;contexts.delete(handle);});
        try {adapter.beginRegistration(handle);ws.send(JSON.stringify({jsonrpc:'2.0',id:'authenticate',result:{authenticated:true}}));} catch {context.active=false;contexts.delete(handle);ws.terminate();}
      });
    });
  });
  const port=options.port??0;if(!Number.isInteger(port)||port<0||port>65535) return fail('GATEWAY_CONFIG_INVALID');
  await new Promise<void>((resolve,reject)=>{http.once('error',reject);http.listen(port,bindHost,()=>{http.off('error',reject);resolve();});});
  const bound=http.address();if(!bound || typeof bound==='string') return fail('GATEWAY_LISTEN_FAILED');
  const defaultPort=secure ? 443 : 80;
  address=`${publicHostname}${bound.port===defaultPort?'':`:${bound.port}`}`;
  const closeSession=async(s:Session)=>{s.active=false;s.reads.clear();for(const response of s.responses) response.destroy();await s.server.close();};
  const expiry=setInterval(()=>{const cutoff=Date.now()-15*60*1000;for(const s of allSessions) if(s.open===0 && s.lastActive<cutoff) void closeSession(s);},60000);expiry.unref();
  return Object.freeze({port:bound.port,
    async revokeClient(token:string) {const grant=clients.find(g=>matches(g.token,token));if(!grant)return;clients.splice(clients.indexOf(grant),1);await Promise.all([...allSessions].filter(s=>s.grant===grant).map(closeSession));},
    disconnectBrowser(token:string) {const grant=browsers.find(g=>matches(g.token,token));if(!grant)return;for(const [h,c] of contexts) if(c.grant===grant){c.active=false;adapter.disconnect(h);}},
    revokeBrowser(token:string) {const grant=browsers.find(g=>matches(g.token,token));if(!grant)return;browsers.splice(browsers.indexOf(grant),1);for(const [h,c] of contexts) if(c.grant===grant){c.active=false;adapter.disconnect(h);}},
    async close() {if(stopped)return;stopped=true;clearInterval(expiry);for(const c of contexts.values()) c.active=false;adapter.close();for(const ws of wsServer.clients) ws.terminate();await Promise.all([...allSessions].map(closeSession));await rpc.close();await new Promise<void>(resolve=>http.close(()=>resolve()));wsServer.close();},
  });
}
