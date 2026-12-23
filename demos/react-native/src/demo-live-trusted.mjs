// The transport factory must supply an already authenticated, peer-verified
// WebSocket. The RN Demo does not enable this agent until a native transport,
// durable grants and non-exportable keys are integrated and verified.
const PROTOCOL = 'axiom-live-trusted/1';
const MAX_FRAME = 12 * 1024 * 1024, MAX_IMAGE = 8 * 1024 * 1024, MAX_IDS = 4096;
const METHODS = ['scene.read','scene.import','scene.patch','scene.screenshot'];
const validId = value => typeof value === 'string' && value.length > 0 && value.length <= 128;
const fail = (code,message) => Object.assign(new Error(message),{rpcCode:code});

export function createTrustedDemoAgent({controller,sessionId,canvasId,newId,openVerifiedSocket,onState = () => {},registrationTimeoutMs = 5000}) {
  if (!controller || ['exportSceneJson','importSceneJson','applyScenePatch'].some(name => typeof controller[name] !== 'function') ||
      !validId(sessionId) || !validId(canvasId) || typeof newId !== 'function' ||
      typeof openVerifiedSocket !== 'function' || typeof onState !== 'function' ||
      !Number.isSafeInteger(registrationTimeoutMs) || registrationTimeoutMs < 1 || registrationTimeoutMs > 5000) throw new Error('INVALID_AGENT_OPTIONS');
  let socket, epoch = 0, granted = false, connectionId, timer, state = 'stopped', queue = Promise.resolve();
  let basisRequired = true, outstanding = 0;
  const report = next => {state = next;try {onState(next);} catch {}};
  const stop = () => {
    granted = false; ++epoch; clearTimeout(timer); connectionId = undefined; basisRequired = true;
    const old = socket; socket = undefined; try {old?.close();} catch {} report('stopped');
  };
  const start = async () => {
    if (granted) throw new Error('ALREADY_STARTED');
    granted = true; const currentEpoch = ++epoch; basisRequired = true; report('connecting');
    let generation,registrationId;
    try {generation = newId();registrationId = newId();} catch (error) {stop();throw error;}
    if (!validId(generation) || !validId(registrationId)) {stop();throw new Error('INVALID_ID');}
    let ws;
    try {ws = await openVerifiedSocket();} catch (error) {if (epoch === currentEpoch) stop(); throw error;}
    if (!granted || epoch !== currentEpoch) {try {ws?.close();} catch {} throw new Error('STOPPED');}
    if (!ws || typeof ws.send !== 'function' || typeof ws.close !== 'function') {stop();throw new Error('INVALID_SOCKET');}
    socket = ws;
    const current = () => granted && epoch === currentEpoch && socket === ws;
    const live = () => current() && ws.readyState === 1;
    const disconnect = () => {if (!current()) return; clearTimeout(timer); socket = undefined;
      connectionId = undefined; basisRequired = true; granted = false; ++epoch;
      try {ws.close();} catch {} report('disconnected');};
    let capabilities = [], seen = new Set([registrationId]), requests = 0, windowStart = Date.now(), registrationSent = false;
    timer = setTimeout(() => {if (current() && !connectionId) disconnect();},registrationTimeoutMs);
    const send = value => {if (!live()) return; try {
      const frame = JSON.stringify(value);
      if (typeof frame !== 'string' || typeof TextEncoder !== 'function' || frame.length > MAX_FRAME ||
          new TextEncoder().encode(frame).byteLength > MAX_FRAME) {disconnect();return;}
      ws.send(frame);
    } catch {disconnect();}};
    ws.onopen = () => {
      if (registrationSent) return;
      void (async () => {
        let info; try {info = await controller.readBuildInfo?.();} catch {}
        if (!live() || registrationSent) return;
        capabilities = METHODS.filter(name => name !== 'scene.screenshot' ||
          info?.features?.imageExport === 1 && typeof controller.exportImage === 'function' && typeof btoa === 'function');
        if (info?.features?.scenePatchAtomic === 1 && typeof controller.applyScenePatchAtomic === 'function') capabilities.push('scene.patchAtomic');
        registrationSent = true;
        send({jsonrpc:'2.0',id:registrationId,method:'session.register',params:{protocol:PROTOCOL,
          sessionId,canvasId,generation,capabilities}});
      })();
    };
    ws.onerror = disconnect; ws.onclose = disconnect;
    ws.onmessage = event => {
      if (!live()) return;
      if (typeof event.data !== 'string' || typeof TextEncoder !== 'function' ||
          event.data.length > MAX_FRAME || new TextEncoder().encode(event.data).byteLength > MAX_FRAME) {disconnect();return;}
      let message; try {message = JSON.parse(event.data);} catch {disconnect();return;}
      if (!connectionId) {
        const result = message?.result;
        if (!registrationSent || message?.jsonrpc !== '2.0' || message.id !== registrationId ||
            Object.keys(message).some(key => !['jsonrpc','id','result'].includes(key)) ||
            !result || result.protocol !== PROTOCOL || !validId(result.connectionId) ||
            Object.keys(result).some(key => !['protocol','connectionId'].includes(key))) {disconnect();return;}
        connectionId = result.connectionId; clearTimeout(timer); report('connected'); return;
      }
      const id = message?.id;
      if (message?.jsonrpc !== '2.0' || !(validId(id) || Number.isSafeInteger(id)) ||
          typeof message.method !== 'string' || seen.has(id) || seen.size >= MAX_IDS) {disconnect();return;}
      seen.add(id);
      if (Date.now() - windowStart >= 10000) {windowStart = Date.now(); requests = 0;}
      if (++requests > 120 || ++outstanding > 32) {
        if (outstanding > 32) outstanding--;
        send({jsonrpc:'2.0',id,error:{code:-32004,message:'LIMIT_EXCEEDED'}}); return;
      }
      const expectedConnection = connectionId;
      const invoke = async () => {
        if (!live()) throw fail(-32001,'ACCESS_DENIED');
        const p = message.params;
        if (!p || typeof p !== 'object' || Array.isArray(p)) throw fail(-32602,'INVALID_PARAMS');
        if (p.target?.sessionId !== sessionId || p.target?.canvasId !== canvasId ||
            p.target?.connectionId !== expectedConnection) throw fail(-32002,'TARGET_UNAVAILABLE');
        if (!capabilities.includes(message.method)) throw fail(-32003,'UNSUPPORTED_CAPABILITY');
        if (message.method === 'scene.read') {const value = await controller.exportSceneJson();if (live()) basisRequired = false;return value;}
        if (message.method === 'scene.screenshot') {
          const image = await controller.exportImage({format:'png'});
          if (image.mimeType !== 'image/png' || !(image.bytes instanceof Uint8Array) || image.bytes.byteLength > MAX_IMAGE || typeof btoa !== 'function')
            throw fail(-32004,'SCREENSHOT_INVALID_OR_TOO_LARGE');
          let binary = '';for (let i = 0; i < image.bytes.length; i += 0x8000) binary += String.fromCharCode(...image.bytes.subarray(i,i+0x8000));
          return {mimeType:'image/png',data:btoa(binary),width:image.width,height:image.height,generation:image.generation};
        }
        if (basisRequired) throw fail(-32006,'READ_REQUIRED');
        if (!Object.hasOwn(p,'basis')) throw fail(-32602,'BASIS_REQUIRED');
        if (message.method === 'scene.import' && !Object.hasOwn(p,'scene')) throw fail(-32602,'SCENE_REQUIRED');
        if (message.method !== 'scene.import' && (!Array.isArray(p.changes) || p.changes.length > 4096)) throw fail(-32602,'INVALID_CHANGES');
        basisRequired = true;
        if (message.method === 'scene.import') return controller.importSceneJson(p.scene,{basis:p.basis});
        if (message.method === 'scene.patchAtomic') return controller.applyScenePatchAtomic(p.changes,{basis:p.basis});
        return controller.applyScenePatch(p.changes,{basis:p.basis});
      };
      const work = queue.then(invoke); queue = work.catch(() => {});
      work.then(result => send({jsonrpc:'2.0',id,result}),error => {
        const sdkCode = typeof error?.code === 'string' && /^[A-Z][A-Z0-9_]{0,63}$/.test(error.code) ? error.code : undefined;
        send({jsonrpc:'2.0',id,error:{code:error?.rpcCode ?? -32603,message:error?.rpcCode ? error.message : 'SDK_ERROR',
          ...(sdkCode ? {data:{sdkCode}} : {})}});
      }).finally(() => {outstanding--;});
    };
    if (ws.readyState === 1) ws.onopen();
  };
  return Object.freeze({start,stop,get state() {return state;},
    get target() {return connectionId ? {sessionId,canvasId,connectionId} : null;}});
}
