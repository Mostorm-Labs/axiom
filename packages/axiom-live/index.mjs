// The host supplies the public SDK controller and explicitly starts this agent.
// The agent owns only connection and authorization state, never document state.
const METHODS = ['scene.read', 'scene.import', 'scene.patch', 'scene.screenshot'];
const MAX_FRAME = 12 * 1024 * 1024, MAX_IMAGE = 8 * 1024 * 1024, MAX_PENDING = 32, MAX_IDS = 4096, MAX_ID_LENGTH = 128;
const fail = (code, message) => Object.assign(new Error(message), {rpcCode: code});
const fresh = () => globalThis.crypto.randomUUID();
const freshScope = () => {
  const words=new Uint32Array(2);globalThis.crypto.getRandomValues(words);
  return ((BigInt(words[0])<<32n)|BigInt(words[1])).toString();
};
const uint = x => typeof x==='string' && /^(0|[1-9][0-9]{0,19})$/.test(x) && BigInt(x)<=0xffffffffffffffffn;
const id128 = x => typeof x==='string' && /^[0-9a-f]{32}$/.test(x) && !/^0+$/.test(x);
const exact = (x,keys) => !!x && typeof x==='object' && !Array.isArray(x) && Object.keys(x).length===keys.length && keys.every(k=>Object.hasOwn(x,k));
// Native owner tokens are hex while Web owner tokens are opaque SDK strings.
const basisValid = b => exact(b,['owner','documentId','target','generation']) && typeof b.owner==='string' && b.owner.length>0 && b.owner.length<=256 && id128(b.documentId) && uint(b.generation) &&
  exact(b.target,['runtimeEpoch','viewId','viewEpoch','attachmentEpoch']) && Object.values(b.target).every(uint);
const sameBasis = (a,b) => basisValid(a) && basisValid(b) && a.owner===b.owner && a.documentId===b.documentId && a.generation===b.generation &&
  ['runtimeEpoch','viewId','viewEpoch','attachmentEpoch'].every(k=>a.target[k]===b.target[k]);
const validShape = x => {
  if(!x || typeof x!=='object' || Array.isArray(x) || Object.keys(x).some(k=>!['objectId','kind','bounds','style'].includes(k)) ||
    !id128(x.objectId) || !['rectangle','ellipse','triangle','diamond','parallelogram'].includes(x.kind) ||
    !exact(x.bounds,['x','y','width','height'])) return false;
  return Object.values(x.bounds).every(n=>typeof n==='number'&&Number.isFinite(n)&&Math.abs(n)<=1e7) && x.bounds.width>0 && x.bounds.height>0 &&
    (x.style===undefined || (x.style && typeof x.style==='object' && !Array.isArray(x.style)));
};
const validTransform = x => exact(x,['objectIds','matrix']) && Array.isArray(x.objectIds) && x.objectIds.length>0 && x.objectIds.length<=4096 &&
  x.objectIds.every(id128) && new Set(x.objectIds).size===x.objectIds.length && Array.isArray(x.matrix) && x.matrix.length===6 &&
  x.matrix.every(n=>typeof n==='number'&&Number.isFinite(n)&&Math.abs(n)<=1e7);
const validManaged = x => exact(x,['managedId','documentId','version','sha256']) && id128(x.managedId) && id128(x.documentId) && uint(x.version) && x.version!=='0' && /^sha256:[0-9a-f]{64}$/.test(x.sha256);
const validCommit = x => exact(x,['operationId','runtimeEpoch','ordinal']) && id128(x.operationId) && uint(x.runtimeEpoch) && uint(x.ordinal);
const validIntentStatus = x => {
  if(!exact(x,['closed','historyApplied','batches']) || typeof x.closed!=='boolean' || typeof x.historyApplied!=='boolean' ||
      !Array.isArray(x.batches) || x.batches.length>4096) return false;
  let count=0;const ids=new Set();
  return x.batches.every(b=>exact(b,['batchId','commits']) && id128(b.batchId) && !ids.has(b.batchId) && !!ids.add(b.batchId) &&
    Array.isArray(b.commits) && (count+=b.commits.length)<=4096 && b.commits.every(c=>exact(c,['operationId','runtimeEpoch','ordinal','generation']) &&
      id128(c.operationId) && uint(c.runtimeEpoch) && uint(c.ordinal) && uint(c.generation)));
};
const objectKinds=['shape','image','vectorPath','text','vectorStroke','dabStroke','connector','sticky','group','section','table'];
const validObjectFilter = x => !!x && typeof x==='object' && !Array.isArray(x) &&
  Object.keys(x).every(k=>['objectId','parentId','kind','selected'].includes(k)) &&
  (x.objectId===undefined || id128(x.objectId)) && (x.parentId===undefined || x.parentId===null || id128(x.parentId)) &&
  (x.kind===undefined || objectKinds.includes(x.kind)) && (x.selected===undefined || typeof x.selected==='boolean');
const safeResources = catalog => {
  if(!catalog || !uint(catalog.revision) || !uint(catalog.binding) || !Array.isArray(catalog.entries) || catalog.entries.length>4096) throw fail(-32004,'INVALID_RESOURCES');
  return {revision:catalog.revision,binding:catalog.binding,entries:catalog.entries.map(e=>{
    if(!id128(e.resourceId) || !Number.isSafeInteger(e.kind) || !uint(e.revision) || !uint(e.byteLength) || !/^sha256:[0-9a-f]{64}$/.test(e.sha256)) throw fail(-32004,'INVALID_RESOURCES');
    return {resourceId:e.resourceId,kind:e.kind,revision:e.revision,byteLength:e.byteLength,sha256:e.sha256};
  })};
};

export function createLiveAgent({controller, sessionId, canvasId, WebSocket: Socket = globalThis.WebSocket,
  onState = () => {}, reconnectDelay = 1000, newGeneration = fresh, atomicPatch = true,
  commands, authorize, sessionName, canvasName}) {
  if (!controller || !sessionId || !canvasId || !Socket) throw new Error('INVALID_AGENT_OPTIONS');
  if ((sessionName !== undefined && (typeof sessionName !== 'string' || sessionName.length > 256)) || (canvasName !== undefined && (typeof canvasName !== 'string' || canvasName.length > 256))) throw new Error('INVALID_AGENT_OPTIONS');
  let socket, timer, epoch = 0, granted = false, connectionId, pending = Promise.resolve();
  let outstanding = 0, basisRequired = true, state = 'stopped', unregister;
  const clearRoute = () => { unregister?.(); unregister = undefined; };
  const report = next => { state = next; try { onState(next); } catch {} };
  const stop = () => {
    granted = false; epoch++; clearTimeout(timer); timer = undefined; connectionId = undefined; clearRoute();
    const old = socket; socket = undefined; if (old) old.close(); report('stopped');
  };
  const start = ({url, token, gateway = false}) => {
    if (granted) throw new Error('ALREADY_STARTED');
    let address; try { address = new URL(url); } catch { throw new Error('INVALID_URL'); }
    const loopback = address.protocol === 'ws:' && ['127.0.0.1', 'localhost'].includes(address.hostname);
    const secureGateway = gateway === true && address.protocol === 'wss:';
    if ((!loopback && !secureGateway) || address.username || address.password || address.search || address.hash)
      throw new Error('LOOPBACK_WEBSOCKET_REQUIRED');
    if (typeof token !== 'string' || !token || typeof gateway !== 'boolean') throw new Error('TOKEN_REQUIRED');
    if (gateway && (!commands || typeof commands.register !== 'function' || typeof commands.execute !== 'function' || typeof authorize !== 'function')) throw new Error('GATEWAY_COMMANDS_REQUIRED');
    const fallbackScope=freshScope();
    granted = true; basisRequired = true;
    const connect = () => {
      if (!granted) return;
      const thisEpoch = ++epoch, generation = newGeneration();
      let ws;
      try { ws = new Socket(address.href); } catch { report('reconnecting'); timer = setTimeout(connect, reconnectDelay); return; }
      socket = ws; connectionId = undefined; report('connecting');
      const current = () => granted && epoch === thisEpoch && socket === ws;
      const live = () => current() && ws.readyState === 1;
      const disconnect = () => {
        if (!current()) return;
        clearTimeout(registrationTimer); socket = undefined; connectionId = undefined; basisRequired = true; clearRoute();
        ws.close(); report('reconnecting'); timer = setTimeout(connect, reconnectDelay);
      };
      let registrationTimer = setTimeout(() => { if (current() && !connectionId) disconnect(); }, 5000);
      let rateWindow = Date.now(), requests = 0;
      const seenIds = new Set();
      let capabilities = [], authenticated = !gateway, projectBasis;
      const register = () => {
        const sendRegistration = info => {
          if (!live()) return;
          capabilities = METHODS.filter(name => name !== 'scene.screenshot' || typeof controller.exportImage === 'function');
          if (atomicPatch && info?.features?.scenePatchAtomic === 1 && typeof controller.applyScenePatchAtomic === 'function') capabilities.push('scene.patchAtomic');
          if (typeof controller.readSceneBasis==='function' && typeof controller.readSceneIndex==='function' && typeof controller.resources?.list==='function' && typeof controller.createShape==='function') capabilities.push('document.basis','document.createShape');
          if (info?.features?.objectHierarchy===1 && typeof controller.readSceneBasis==='function' && typeof controller.readObjectHierarchy==='function') capabilities.push('document.query');
          if (typeof controller.readSelection==='function') capabilities.push('document.selection');
          if (capabilities.includes('document.basis') && typeof controller.transformObjects==='function') capabilities.push('document.transform');
          if (info?.features?.programmaticIntentGroup===1 && capabilities.includes('document.basis') && capabilities.includes('document.selection') &&
              ['beginIntentGroup','readIntentGroup','finishIntentGroup','previewIntentGroupTransform','transformIntentGroup','insertIntentGroupShapes'].every(k=>typeof controller[k]==='function'))
            capabilities.push('document.intentBegin','document.intentRead','document.intentFinish','document.intentPreview','document.intentTransform','document.intentInsert');
          if (capabilities.includes('document.basis') && typeof controller.managedInfo==='function' && typeof controller.saveManagedVersion==='function') capabilities.push('document.managedInfo','document.managedSave');
          ws.send(JSON.stringify({jsonrpc:'2.0', id:'register', method:'session.register',
            params:gateway ? {protocol:'axiom-live-trusted/1', sessionId, canvasId, generation, capabilities, ...(sessionName === undefined ? {} : {sessionName}), ...(canvasName === undefined ? {} : {canvasName})}
              : {protocol:'axiom-live/1', token, sessionId, canvasId, generation, capabilities, ...(sessionName === undefined ? {} : {sessionName}), ...(canvasName === undefined ? {} : {canvasName})}}));
        };
        try {
          const info = controller.readBuildInfo?.();
          if (info && typeof info.then === 'function') Promise.resolve(info).then(sendRegistration, () => sendRegistration(undefined));
          else sendRegistration(info);
        } catch { sendRegistration(undefined); }
      };
      ws.onopen = () => { if (gateway) ws.send(JSON.stringify({jsonrpc:'2.0',id:'authenticate',method:'session.authenticate',params:{token}})); else register(); };
      ws.onclose = () => {
        clearTimeout(registrationTimer);
        if (!current()) return;
        socket = undefined; connectionId = undefined; basisRequired = true; clearRoute();
        report('reconnecting'); timer = setTimeout(connect, reconnectDelay);
      };
      ws.onerror = () => { if (current()) disconnect(); };
      ws.onmessage = event => {
        if (!live()) return;
        if (typeof event.data !== 'string' || event.data.length > MAX_FRAME || new TextEncoder().encode(event.data).byteLength > MAX_FRAME) { disconnect(); return; }
        let message; try { message = JSON.parse(event.data); } catch { disconnect(); return; }
        if (!authenticated) {
          if (message?.jsonrpc !== '2.0' || message.id !== 'authenticate' || message.result?.authenticated !== true) { disconnect(); return; }
          authenticated = true; register(); return;
        }
        if (!connectionId) {
          if (message?.jsonrpc !== '2.0' || message.id !== 'register' || typeof message.result?.connectionId !== 'string' || !message.result.connectionId) { disconnect(); return; }
          if (gateway && message.result.protocol !== 'axiom-live-trusted/1') { disconnect(); return; }
          connectionId = message.result.connectionId;
          if (gateway) {
            try { unregister = commands.register({target:{sessionId,canvasId,connectionId},controller,authorize:(permission, target) => live() && authorize(permission,target) === true}); }
            catch { disconnect(); return; }
          }
          clearTimeout(registrationTimer); report('connected'); return;
        }
        const id = message?.id;
        if (message?.jsonrpc !== '2.0' || !(typeof id === 'string' && id.length <= MAX_ID_LENGTH || Number.isSafeInteger(id)) || typeof message.method !== 'string') { disconnect(); return; }
        // Keep every ID until disconnect. Eviction would permit an old write to run twice.
        if (seenIds.has(id) || seenIds.size >= MAX_IDS) { disconnect(); return; }
        seenIds.add(id);
        if (Date.now() - rateWindow >= 10000) { rateWindow = Date.now(); requests = 0; }
        if (++requests > 120) { ws.send(JSON.stringify({jsonrpc:'2.0', id, error:{code:-32004,message:'LIMIT_EXCEEDED'}})); return; }
        if (++outstanding > MAX_PENDING) { outstanding--; ws.send(JSON.stringify({jsonrpc:'2.0', id, error:{code:-32004,message:'LIMIT_EXCEEDED'}})); return; }
        const targetConnection = connectionId;
        const invoke = async () => {
          if (!live()) throw fail(-32001, 'ACCESS_DENIED');
          const p = message.params;
          if (!p || typeof p !== 'object' || Array.isArray(p)) throw fail(-32602, 'INVALID_PARAMS');
          if (p.target?.sessionId !== sessionId || p.target?.canvasId !== canvasId || p.target?.connectionId !== targetConnection) throw fail(-32002, 'TARGET_UNAVAILABLE');
          if (!capabilities.includes(message.method)) throw fail(-32003, 'UNSUPPORTED_CAPABILITY');
          if (message.method==='document.selection') {
            if(!exact(p,['target'])) throw fail(-32602,'INVALID_PARAMS');
            const canRead=()=>{try{return live() && (!gateway || authorize('read',p.target)===true);}catch{return false;}};
            if(!canRead()) throw fail(-32001,'ACCESS_DENIED');
            const s=await controller.readSelection();
            if(!s || s.status!==1 || !uint(s.generation) || !uint(s.selectionRevision) || !Array.isArray(s.roots) || s.roots.length>4096 || s.count!==s.roots.length ||
                !s.roots.every(id128) || new Set(s.roots).size!==s.roots.length ||
                !(s.roots.length===0 ? s.primary==='0'.repeat(32) : s.primary===s.roots[0]) || !(s.groupScope===null || id128(s.groupScope))) throw fail(-32004,'INVALID_SELECTION');
            if(s.scopeEpoch!==undefined && !uint(s.scopeEpoch))throw fail(-32004,'INVALID_SELECTION');
            if(!canRead()) throw fail(-32001,'ACCESS_DENIED');
            return {generation:s.generation,selectionRevision:s.selectionRevision,roots:s.roots,primary:s.primary==='0'.repeat(32)?null:s.primary,groupScope:s.groupScope,scopeEpoch:s.scopeEpoch??fallbackScope};
          }
          if (message.method==='document.query') {
            if(!exact(p,['target','filter']) || !validObjectFilter(p.filter)) throw fail(-32602,'INVALID_PARAMS');
            const canRead=()=>{try{return live() && (!gateway || authorize('read',p.target)===true);}catch{return false;}};
            if(!canRead()) throw fail(-32001,'ACCESS_DENIED');
            const basis=await controller.readSceneBasis(), hierarchy=await controller.readObjectHierarchy(), after=await controller.readSceneBasis();
            if(!basisValid(basis) || !sameBasis(basis,after) || !hierarchy || hierarchy.generation!==basis.generation ||
                !uint(hierarchy.selectionRevision) || !Array.isArray(hierarchy.objects) || hierarchy.objects.length>4096 ||
                !hierarchy.objects.every(o=>exact(o,['objectId','parentId','kind','transform','selected']) && id128(o.objectId) &&
                  (o.parentId===null || id128(o.parentId)) && objectKinds.includes(o.kind) && typeof o.selected==='boolean' &&
                  Array.isArray(o.transform) && o.transform.length===6 && o.transform.every(Number.isFinite))) throw fail(-32006,'STALE');
            if(!canRead()) throw fail(-32001,'ACCESS_DENIED');
            const filter=p.filter;
            return {basis,selectionRevision:hierarchy.selectionRevision,objects:hierarchy.objects.filter(o=>
              Object.keys(filter).every(k=>o[k]===filter[k]))};
          }
          if(message.method==='document.managedInfo') {
            if(!exact(p,['target'])) throw fail(-32602,'INVALID_PARAMS');
            const canRead=()=>{try{return live() && (!gateway || authorize('read',p.target)===true);}catch{return false;}};
            if(!canRead())throw fail(-32001,'ACCESS_DENIED');
            let value;
            try {value=await controller.managedInfo();}
            catch(error) {if(error?.message==='MANAGED_NOT_IMPORTED')value={status:'saveAsRequired'};else throw error;}
            if(!validManaged(value) && !(exact(value,['status']) && value.status==='saveAsRequired'))throw fail(-32004,'INVALID_MANAGED_INFO');
            if(!canRead())throw fail(-32001,'ACCESS_DENIED');return value;
          }
          if (['document.intentBegin','document.intentRead','document.intentFinish','document.intentPreview','document.intentTransform','document.intentInsert'].includes(message.method)) {
            const method=message.method, writing=method!=='document.intentRead';
            const canAccess=()=>{try{return live() && (!gateway || authorize(writing?'write':'read',p.target)===true);}catch{return false;}};
            const transform=method==='document.intentPreview'||method==='document.intentTransform',insert=method==='document.intentInsert';
            const fields=['target','basis','groupId','scopeEpoch',...(transform?['batchId','transform']:insert?['batchId','objects']:[])];
            if(!exact(p,fields) || !id128(p.groupId) || !(p.scopeEpoch===null || uint(p.scopeEpoch)) ||
                ((transform||insert) && !id128(p.batchId)) || (transform && !validTransform(p.transform)) ||
                (insert && (!Array.isArray(p.objects) || p.objects.length===0 || p.objects.length>4096))) throw fail(-32602,'INVALID_PARAMS');
            if(!canAccess())throw fail(-32001,'ACCESS_DENIED');
            if(!projectBasis || !sameBasis(projectBasis,p.basis))throw fail(-32006,'READ_REQUIRED');
            const basis=projectBasis;projectBasis=undefined;basisRequired=true;
            if(!sameBasis(basis,await controller.readSceneBasis()))throw fail(-32006,'STALE');
            const scope=async()=>{const selection=await controller.readSelection();return selection?.scopeEpoch ?? fallbackScope;};
            if(await scope()!==p.scopeEpoch || !canAccess())throw fail(-32002,'TARGET_UNAVAILABLE');
            const common={groupId:p.groupId,basis};
            const result=method==='document.intentBegin'?await controller.beginIntentGroup(common):
              method==='document.intentRead'?await controller.readIntentGroup(common):
              method==='document.intentFinish'?await controller.finishIntentGroup(common):
              method==='document.intentInsert'?await controller.insertIntentGroupShapes({...common,batchId:p.batchId,objects:p.objects}):
              method==='document.intentPreview'?await controller.previewIntentGroupTransform({...common,batchId:p.batchId,...p.transform}):
              await controller.transformIntentGroup({...common,batchId:p.batchId,...p.transform});
            if(!canAccess() || await scope()!==p.scopeEpoch || !canAccess())throw fail(-32002,'TARGET_UNAVAILABLE');
            const valid=method==='document.intentRead'?validIntentStatus(result):
              method==='document.intentBegin'||method==='document.intentFinish'?exact(result,['ok']) && result.ok===true:
              method==='document.intentPreview'?exact(result,['ok','changed','preview']) && result.ok===true && typeof result.changed==='boolean' &&
                Array.isArray(result.preview) && result.preview.length<=4096 && result.preview.every(v=>exact(v,['objectId','matrix']) && id128(v.objectId) && Array.isArray(v.matrix) && v.matrix.length===6 && v.matrix.every(Number.isFinite)):
              method==='document.intentInsert'?exact(result,['ok','changed','generation','commit']) && result.ok===true && result.changed===true && uint(result.generation) && validCommit(result.commit):
              !!result && result.ok===true && typeof result.changed==='boolean' && (result.changed?exact(result,['ok','changed','commit']) && validCommit(result.commit):exact(result,['ok','changed']));
            if(!valid)throw fail(-32004,'INVALID_INTENT_RESULT');
            return result;
          }
          if (message.method==='document.basis' || message.method==='document.createShape' || message.method==='document.transform' || message.method==='document.managedSave') {
            const writing=message.method!=='document.basis';
            const canAccess=()=>{try{return live() && (!gateway || authorize(writing?'write':'read',p.target)===true);}catch{return false;}};
            if(!canAccess()) throw fail(-32001,'ACCESS_DENIED');
            if(!writing) {
              if(!exact(p,['target'])) throw fail(-32602,'INVALID_PARAMS');
              projectBasis=undefined;basisRequired=true;
              const readIndex=async()=>{try{return await controller.readSceneIndex();}catch(error){if(error?.code==='UNSUPPORTED')return null;throw error;}};
              const basis=await controller.readSceneBasis(), index=await readIndex();
              const readVisible=async()=>{
                if(index!==null || typeof controller.queryObjects!=='function')return undefined;
                const query=await controller.queryObjects();
                if(!query || !Array.isArray(query.objects) || query.objects.length>4096 || query.objects.some(item=>!item || typeof item!=='object'))throw fail(-32006,'STALE');
                return {generation:query.generation,objects:query.objects.map(({objectId,kind})=>({objectId,kind}))};
              };
              const visibleIndex=await readVisible();
              const resources=safeResources(await controller.resources.list());
              const finalResources=safeResources(await controller.resources.list()), finalIndex=await readIndex(), finalVisible=await readVisible(), after=await controller.readSceneBasis();
              const validIndex=value=>exact(value,['generation','objects']) && Array.isArray(value.objects) && value.objects.length<=4096 &&
                value.objects.every(e=>exact(e,['objectId','kind']) && id128(e.objectId) && ['shape','image','vectorPath','text','vectorStroke','dabStroke','connector','sticky','group','section','table'].includes(e.kind)) && value.generation===basis?.generation;
              if(!basisValid(basis) || !sameBasis(basis,after) || (index!==null && !validIndex(index)) || (visibleIndex!==undefined && !validIndex(visibleIndex)) ||
                 JSON.stringify(index)!==JSON.stringify(finalIndex) || JSON.stringify(visibleIndex)!==JSON.stringify(finalVisible) || JSON.stringify(resources)!==JSON.stringify(finalResources)) throw fail(-32006,'STALE');
              if(!canAccess()) throw fail(-32001,'ACCESS_DENIED');
              projectBasis=structuredClone(basis);return {basis,index,resources,...(index===null?{indexStatus:'unsupported',...(visibleIndex===undefined?{}:{visibleIndex})}:{})};
            }
            const shapeWrite=message.method==='document.createShape',managedWrite=message.method==='document.managedSave',inputKey=shapeWrite?'shape':managedWrite?'managed':'transform';
            if(!exact(p,['target','basis',inputKey]) || !(shapeWrite?validShape(p.shape):managedWrite?validManaged(p.managed):validTransform(p.transform))) throw fail(-32602,'INVALID_PARAMS');
            if(!projectBasis || !sameBasis(projectBasis,p.basis)) throw fail(-32006,'READ_REQUIRED');
            const basis=projectBasis;projectBasis=undefined;basisRequired=true;
            if(!sameBasis(basis,await controller.readSceneBasis())) throw fail(-32006,'STALE');
            if(!canAccess()) throw fail(-32001,'ACCESS_DENIED');
            let result;
            try {result=shapeWrite ? await controller.createShape({...p.shape,generation:basis.generation}) : managedWrite ? await controller.saveManagedVersion(p.managed) : await controller.transformObjects({...p.transform,generation:basis.generation});}
            catch(error) {
              if(managedWrite && error?.message==='MANAGED_VERSION_CONFLICT')result={status:'conflict'};
              else if(managedWrite && error?.message==='MANAGED_NOT_IMPORTED')result={status:'saveAsRequired'};
              else throw error;
            }
            if(!canAccess()) throw fail(-32001,'ACCESS_DENIED');
            return result;
          }
          if(message.method==='scene.read' || ['scene.import','scene.patch','scene.patchAtomic'].includes(message.method)) projectBasis=undefined;
          if (gateway) {
            const mapping = {'scene.read':'live_read','scene.screenshot':'live_screenshot','scene.import':'live_import','scene.patch':'live_patch','scene.patchAtomic':'live_patch_atomic'};
            const command = mapping[message.method];
            const request = {command, target:p.target};
            if (message.method === 'scene.import') { request.basis=p.basis; request.scene=p.scene; }
            if (message.method === 'scene.patch' || message.method === 'scene.patchAtomic') { request.basis=p.basis; request.changes=p.changes; }
            const result = await commands.execute(request);
            let stillAuthorized = false;
            try { stillAuthorized = live() && authorize(['scene.import','scene.patch','scene.patchAtomic'].includes(message.method) ? 'write' : 'read', p.target) === true; } catch {}
            if (!stillAuthorized) throw fail(-32001, 'ACCESS_DENIED');
            if (message.method !== 'scene.screenshot') return result;
            let binary = ''; for (let i = 0; i < result.bytes.length; i += 0x8000) binary += String.fromCharCode(...result.bytes.subarray(i, i + 0x8000));
            return {mimeType:result.mimeType,data:btoa(binary),width:result.width,height:result.height,generation:result.generation};
          }
          if (message.method === 'scene.read') { const value = await controller.exportSceneJson(); if (live()) basisRequired = false; return value; }
          if (message.method === 'scene.screenshot') {
            const image = await controller.exportImage({format:'png'});
            if (image.mimeType !== 'image/png' || !(image.bytes instanceof Uint8Array) || image.bytes.byteLength > MAX_IMAGE) throw fail(-32004, 'SCREENSHOT_INVALID_OR_TOO_LARGE');
            let binary = ''; for (let i = 0; i < image.bytes.length; i += 0x8000) binary += String.fromCharCode(...image.bytes.subarray(i, i + 0x8000));
            return {mimeType:image.mimeType, data:btoa(binary), width:image.width, height:image.height, generation:image.generation};
          }
          if (basisRequired) throw fail(-32006, 'READ_REQUIRED');
          if (!Object.hasOwn(p, 'basis')) throw fail(-32602, 'BASIS_REQUIRED');
          let result;
          if (message.method === 'scene.import') {
            if (!Object.hasOwn(p, 'scene')) throw fail(-32602, 'SCENE_REQUIRED');
            basisRequired = true;
            try { result = await controller.importSceneJson(p.scene, {basis:p.basis}); }
            catch (error) { basisRequired = true; throw error; }
          } else {
            if (!Array.isArray(p.changes) || p.changes.length > 4096) throw fail(-32602, 'INVALID_CHANGES');
            basisRequired = true;
            try { result = await (message.method === 'scene.patchAtomic' ? controller.applyScenePatchAtomic(p.changes, {basis:p.basis}) : controller.applyScenePatch(p.changes, {basis:p.basis})); }
            catch (error) { basisRequired = true; throw error; }
          }
          if (result?.failed?.outcome === 'unknown' || result?.failed?.code === 'STALE') basisRequired = true;
          return result;
        };
        const work = pending.then(invoke);
        pending = work.catch(() => {});
        work.then(result => { if (live()) ws.send(JSON.stringify({jsonrpc:'2.0', id, result})); }, error => {
          const sdkCode = typeof error?.code === 'string' && /^[A-Z][A-Z0-9_]{0,63}$/.test(error.code) ? error.code : undefined;
          if (live()) ws.send(JSON.stringify({jsonrpc:'2.0', id, error:{code:error?.rpcCode ?? -32603, message:error?.rpcCode ? error.message : 'SDK_ERROR', ...(sdkCode ? {data:{sdkCode}} : {})}}));
        }).finally(() => { outstanding--; });
      };
    };
    connect();
  };
  return Object.freeze({start, stop, get state() { return state; },
    get target() { return connectionId ? {sessionId, canvasId, connectionId} : null; }});
}
