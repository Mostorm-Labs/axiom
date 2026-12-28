// Opt-in loopback host for one W5 owner. This is not a general Agent endpoint.
// The caller serializes owner operations with its own trusted stdin actions.
import {createServer} from 'node:http';
import {randomBytes} from 'node:crypto';
import {readFile,realpath,stat} from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {WebSocketServer,WebSocket} from 'ws';

const pageRoot=fileURLToPath(new URL('./managed-web/',import.meta.url));
const checkpointFile=fileURLToPath(new URL('../../../sdk/native/node/checkpoint.mjs',import.meta.url));
const projectFile=fileURLToPath(new URL('../../../sdk/native/node/project-bundle.mjs',import.meta.url));
// Only the repository's licensed SDK faces are served. Project/user resource
// bytes are never exposed through these uncredentialed static routes.
const staticFonts=new Map([
  ['/sdk/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',fileURLToPath(new URL('../../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url))],
  ['/sdk/fonts/Xiaolai/Xiaolai-Regular.ttf',fileURLToPath(new URL('../../../assets/fonts/imported/Xiaolai/Xiaolai-Regular.ttf',import.meta.url))],
]);
const exact=(x,keys)=>!!x && typeof x==='object' && !Array.isArray(x) && Object.keys(x).length===keys.length && keys.every(k=>Object.hasOwn(x,k));
const stamp=({managedId,documentId,version,sha256})=>({managedId,documentId,version,sha256});
const sameStamp=(a,b)=>exact(a,['managedId','documentId','version','sha256']) && Object.keys(a).every(k=>a[k]===b?.[k]);
const safeBuild=(a,b)=>exact(a,['sdkVersion','apiVersion','sourceRevision','dirty']) && typeof a.sdkVersion==='string' && Number.isInteger(a.apiVersion) &&
  typeof a.sourceRevision==='string' && typeof a.dirty==='boolean' && Object.keys(a).every(k=>a[k]===b?.[k]);
const buildStamp=({sdkVersion,apiVersion,sourceRevision,dirty})=>({sdkVersion,apiVersion,sourceRevision,dirty});
const fail=code=>{throw Error(code);};

export async function startManagedWeb({owner,sdkDirectory,run,stopAgent,onPair=()=>{},recoveryOnly=false}) {
  if(!owner || typeof run!=='function' || typeof stopAgent!=='function' || typeof sdkDirectory!=='string' || !path.isAbsolute(sdkDirectory)) fail('INVALID_CONFIG');
  const sdk=await realpath(sdkDirectory);
  if(sdk!==sdkDirectory || !(await stat(sdk)).isDirectory()) fail('INVALID_CONFIG');
  // The installed SDK keeps the loader under internal/ and the engine beside the facade.
  for(const asset of ['axiom.mjs','internal/axiom.mjs','axiom.wasm']) {
    if(!(await stat(path.join(sdk,asset))).isFile())fail('INVALID_CONFIG');
  }
  const nativeBuild=buildStamp(recoveryOnly?await owner.readBuildForRecovery():await owner.controller.readBuildInfo());
  const sessions=new Set(),connections=new Set(),usedCodes=new Set();let active,stopped=false,lostBrowser=recoveryOnly,hostHeader,origin,generation=0;
  const headers={
    'cache-control':'no-store','x-content-type-options':'nosniff','referrer-policy':'no-referrer',
    'cross-origin-opener-policy':'same-origin','cross-origin-embedder-policy':'require-corp','cross-origin-resource-policy':'same-origin',
    'content-security-policy':"default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; connect-src 'self'; img-src 'self' blob:; worker-src 'self' blob:; base-uri 'none'; frame-ancestors 'none'; form-action 'none'",
  };
  const local=req=>req.socket.remoteAddress==='127.0.0.1' && req.headers.host===hostHeader;
  const trustedSource=req=>{
    const site=req.headers['sec-fetch-site'];
    if(site!==undefined && site!=='same-origin' && site!=='none')return false;
    if(req.headers.origin!==undefined && req.headers.origin!==origin)return false;
    if(req.headers.referer!==undefined) {try{if(new URL(req.headers.referer).origin!==origin)return false;}catch{return false;}}
    return true;
  };
  const send=(s,value)=>{if(s.ws.readyState===WebSocket.OPEN)try{s.ws.send(JSON.stringify(value));}catch{invalidate(s);}};
  const alive=s=>!stopped && !s.invalid && active===s && s.authorized && s.generation===s.grantGeneration && s.ws.readyState===WebSocket.OPEN && Date.now()<s.expiresAt;
  function invalidate(s,finalMessage) {
    if(s.invalid)return;s.invalid=true;s.authorized=false;clearTimeout(s.timer);
    if(active===s)active=undefined;
    // A browser close is not a close receipt. Keep W5's browser marker and
    // never grant a replacement writer without explicit reconciliation.
    if(['opening','browser','returning'].includes(s.state)) {lostBrowser=true;owner.revoke();}
    try {
      if(finalMessage && s.ws.readyState===WebSocket.OPEN) {
        const timer=setTimeout(()=>s.ws.terminate(),1000);timer.unref();
        s.ws.send(JSON.stringify(finalMessage),()=>{clearTimeout(timer);s.ws.terminate();});
      } else s.ws.terminate();
    }catch{try{s.ws.terminate();}catch{}}
  }
  const server=createServer((req,res)=>{void (async()=>{
    if(!local(req) || req.method!=='GET' || !trustedSource(req)) {res.writeHead(403,headers);res.end();return;}
    const raw=req.url || '';if(raw.includes('%') || raw.includes('?') || raw.includes('#') || raw.includes('..')) {res.writeHead(404,headers);res.end();return;}
    let file,type;
    if(raw==='/') {file=path.join(pageRoot,'index.html');type='text/html; charset=utf-8';}
    else if(raw==='/app.mjs') {file=path.join(pageRoot,'app.mjs');type='text/javascript; charset=utf-8';}
    else if(raw==='/style.css') {file=path.join(pageRoot,'style.css');type='text/css; charset=utf-8';}
    else if(raw==='/checkpoint.mjs') {file=checkpointFile;type='text/javascript; charset=utf-8';}
    else if(raw==='/project-bundle.mjs') {file=projectFile;type='text/javascript; charset=utf-8';}
    else if(staticFonts.has(raw)) {file=staticFonts.get(raw);type='font/otf';}
    else if(/^\/sdk\/(?:[A-Za-z0-9_-]+\/)*[A-Za-z0-9_.-]+\.(?:mjs|wasm)$/.test(raw)) {
      file=await realpath(path.join(sdk,raw.slice(5)));
      if(!file.startsWith(sdk+path.sep))throw Error('invalid');type=raw.endsWith('.wasm')?'application/wasm':'text/javascript; charset=utf-8';
    } else {res.writeHead(404,headers);res.end();return;}
    const data=await readFile(file);res.writeHead(200,{...headers,'content-type':type});res.end(data);
  })().catch(()=>{if(!res.headersSent)res.writeHead(404,headers);res.end();});});
  server.maxConnections=32;server.headersTimeout=5000;server.requestTimeout=15000;server.keepAliveTimeout=3000;
  const wss=new WebSocketServer({noServer:true,maxPayload:64*1024*1024,perMessageDeflate:false});
  server.on('connection',socket=>{connections.add(socket);socket.on('error',()=>{});socket.on('close',()=>connections.delete(socket));});
  server.on('clientError',(_error,socket)=>socket.destroy());
  server.on('upgrade',(req,socket,head)=>{
    if(stopped || !local(req) || !trustedSource(req) || req.url!=='/session' || req.headers.origin!==origin || sessions.size>=8) {socket.write('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');socket.destroy();return;}
    wss.handleUpgrade(req,socket,head,ws=>wss.emit('connection',ws));
  });
  wss.on('connection',ws=>{
    const s={ws,generation:++generation,state:'new',invalid:false,authorized:false,ids:new Set(),busy:false,timer:null};sessions.add(s);
    const expire=()=>invalidate(s);
    s.timer=setTimeout(expire,60000);s.timer.unref();
    ws.on('close',()=>{invalidate(s);sessions.delete(s);});ws.on('error',()=>invalidate(s));
    ws.on('message',(data,isBinary)=>{
      if(isBinary || s.invalid) {invalidate(s);return;}
      let m;try{m=JSON.parse(data.toString());}catch{invalidate(s);return;}
      if(!m || typeof m!=='object' || Array.isArray(m) || !Number.isSafeInteger(m.id) || m.id<1 || typeof m.action!=='string' || s.ids.has(m.id) || s.ids.size>=1024) {invalidate(s);return;}
      s.ids.add(m.id);
      const reply=(result,error)=>send(s,error?{id:m.id,error}:{id:m.id,result});
      if(m.action==='pair') {
        if(!exact(m,['id','action']) || s.state!=='new' || usedCodes.size>=8192) {reply(undefined,'PAIRING_UNAVAILABLE');return;}
        let code;do{code=randomBytes(8).toString('hex');}while(usedCodes.has(code));usedCodes.add(code);
        s.code=code;s.state='pending';s.pairExpires=Date.now()+60000;
        clearTimeout(s.timer);s.timer=setTimeout(expire,60000);s.timer.unref();send(s,{event:'pairing',code});
        try{onPair(code);}catch{}reply({status:'pending'});return;
      }
      if(!alive(s)) {reply(undefined,'NOT_AUTHORIZED');return;}
      if(s.busy) {reply(undefined,'BUSY');return;}s.busy=true;
      void run(async()=>{
        if(!alive(s))return fail('NOT_AUTHORIZED');
        if(m.action==='open') {
          if(!exact(m,['id','action','expected','build']))return fail('INVALID_REQUEST');
          if(!sameStamp(m.expected,s.managed))return fail('VERSION_CONFLICT');
          if(!safeBuild(m.build,nativeBuild))return fail('SDK_INCOMPATIBLE');
          if(s.state!=='approved' && s.state!=='returned')return fail('INVALID_STATE');
          if(s.recovery) {
            const result=await owner.readManagedForRecovery();
            if(!alive(s))return fail('NOT_AUTHORIZED');
            if(!sameStamp(s.managed,result.managed))return fail('VERSION_CONFLICT');
            s.state='view';return {mode:'view',recovery:true,project:Buffer.from(result.bytes).toString('base64'),managed:s.managed};
          }
          const lease=owner.managedLease();if(!sameStamp(s.managed,stamp(lease)))return fail('VERSION_CONFLICT');
          const bytes=await owner.readManaged(lease);if(!alive(s))return fail('NOT_AUTHORIZED');
          if(!s.permissions.includes('write')) {s.state='view';return {mode:'view',project:Buffer.from(bytes).toString('base64'),managed:s.managed};}
          s.state='opening';const checkpoint=await owner.giveToBrowser(stopAgent);
          if(!alive(s))return fail('OUTCOME_UNKNOWN');
          s.state='browser';s.revision=owner.nextRevision;
          return {mode:'edit',checkpoint,revision:s.revision,managed:s.managed};
        }
        if(m.action==='closeView') {
          if(!exact(m,['id','action']) || s.state!=='view')return fail('INVALID_STATE');
          s.state='returned';return {status:'returned',managed:s.managed};
        }
        if(m.action==='save' || m.action==='return') {
          if(!s.permissions.includes('write'))return fail('WRITE_REQUIRED');
          if(!exact(m,['id','action','expected','checkpoint']) || s.state!=='browser' || !sameStamp(m.expected,s.managed))return fail('VERSION_CONFLICT');
          if(!m.checkpoint || m.checkpoint.restore?.documentRevision!==s.revision || m.checkpoint.documentId!==s.managed.documentId)return fail('CHECKPOINT_INVALID');
          s.state='returning';
          await owner.takeFromBrowser(async revision=>{if(revision!==s.revision) return fail('VERSION_CONFLICT');return m.checkpoint;});
          if(!alive(s))return fail('OUTCOME_UNKNOWN');
          owner.authorize();const lease=owner.managedLease();
          if(!sameStamp(s.managed,stamp(lease)))return fail('VERSION_CONFLICT');
          await owner.readManaged(lease);if(!alive(s))return fail('OUTCOME_UNKNOWN');
          if(m.action==='save') {
            const updated=await owner.saveManaged(lease);
            if(!alive(s))return fail('OUTCOME_UNKNOWN');
            s.managed=stamp(updated);
          }
          s.state='returned';return {status:m.action==='save'?'saved':'returned',managed:s.managed};
        }
        return fail('INVALID_ACTION');
      }).then(result=>reply(result),error=>{
        const allowed=['NOT_AUTHORIZED','INVALID_REQUEST','SDK_INCOMPATIBLE','VERSION_CONFLICT','WRITE_REQUIRED','INVALID_STATE','CHECKPOINT_INVALID','OWNER_UNAVAILABLE','MANAGED_SOURCE_CHANGED','MANAGED_FILE_MISSING','MANAGED_FILE_INVALID','MANAGED_VERSION_CONFLICT','PROJECT_INVALID','PROJECT_VERSION_UNSUPPORTED','PROJECT_RESOURCE_CORRUPT','PROJECT_RESOURCE_MISSING','OUTCOME_UNKNOWN'];
        const code=allowed.includes(error?.message)?error.message:(s.state==='returning'||s.state==='opening'?'OUTCOME_UNKNOWN':'HOST_FAILED');
        if(s.state==='returning'||s.state==='opening') {owner.revoke();invalidate(s,{id:m.id,error:code});}
        else reply(undefined,code);
      }).finally(()=>{s.busy=false;});
    });
  });
  await new Promise((resolve,reject)=>{server.once('error',reject);server.listen(0,'127.0.0.1',resolve);});
  const port=server.address().port;hostHeader=`127.0.0.1:${port}`;origin=`http://${hostHeader}`;
  headers['content-security-policy']=`default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; connect-src 'self' ws://${hostHeader}; img-src 'self' blob:; worker-src 'self' blob:; base-uri 'none'; frame-ancestors 'none'; form-action 'none'`;
  return Object.freeze({
    url:origin+'/',
    pending() {return [...sessions].filter(s=>!s.invalid && s.state==='pending' && Date.now()<s.pairExpires).map(s=>({code:s.code,expiresAt:s.pairExpires}));},
    async approve({code,managedId,documentId,permissions,ttlSeconds}) {
      const s=[...sessions].find(x=>x.code===code && x.state==='pending' && !x.invalid && x.ws.readyState===WebSocket.OPEN && Date.now()<x.pairExpires);
      if(!s || active) return fail('PAIRING_UNAVAILABLE');
      if(!Array.isArray(permissions) || !(permissions.length===1 && permissions[0]==='read' || permissions.length===2 && permissions[0]==='read' && permissions[1]==='write') || !Number.isInteger(ttlSeconds) || ttlSeconds<1 || ttlSeconds>3600) return fail('INVALID_REQUEST');
      if(lostBrowser && permissions.includes('write'))return fail('WEB_RECOVERY_REQUIRED');
      const managed=lostBrowser ? (await owner.readManagedForRecovery()).managed : stamp(owner.managedLease());
      if(s.invalid || s.state!=='pending' || s.ws.readyState!==WebSocket.OPEN || Date.now()>=s.pairExpires || active)return fail('PAIRING_UNAVAILABLE');
      if(managed.managedId!==managedId || managed.documentId!==documentId) return fail('MANAGED_IDENTITY_MISMATCH');
      s.managed=managed;s.permissions=[...permissions];s.recovery=lostBrowser;s.grantGeneration=s.generation;s.authorized=true;s.state='approved';s.expiresAt=Date.now()+ttlSeconds*1000;active=s;
      clearTimeout(s.timer);s.timer=setTimeout(()=>invalidate(s),ttlSeconds*1000);s.timer.unref();
      send(s,{event:'approved',permissions:s.permissions,managed});return {approved:true,expiresAt:s.expiresAt};
    },
    revoke(code) {const s=[...sessions].find(x=>!x.invalid && x.code===code);if(!s)return fail('PAIRING_UNAVAILABLE');invalidate(s);return {revoked:true};},
    fence() {for(const s of sessions)invalidate(s);},
    get ownsBrowser() {return lostBrowser || [...sessions].some(s=>!s.invalid && ['opening','browser','returning'].includes(s.state));},
    get recoveryRequired() {return lostBrowser;},
    async close() {if(stopped)return;stopped=true;for(const s of sessions)invalidate(s);wss.close();await new Promise(resolve=>{server.close(resolve);for(const socket of connections)socket.destroy();});},
  });
}
