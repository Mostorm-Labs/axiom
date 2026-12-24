// The host supplies the public SDK controller and explicitly starts this agent.
// The agent owns only connection and authorization state, never document state.
const METHODS = ['scene.read', 'scene.import', 'scene.patch', 'scene.screenshot'];
const MAX_FRAME = 12 * 1024 * 1024, MAX_IMAGE = 8 * 1024 * 1024, MAX_PENDING = 32, MAX_IDS = 4096, MAX_ID_LENGTH = 128;
const fail = (code, message) => Object.assign(new Error(message), {rpcCode: code});
const fresh = () => globalThis.crypto.randomUUID();

function utf8Size(value) {
  let size = 0;
  for (const character of value) {
    const code = character.codePointAt(0);
    size += code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
  }
  return size;
}

function loopbackAddress(url) {
  // React Native's URL only implements HTTP(S) host access. Validate a plain
  // loopback endpoint directly before using the full URL parser on other hosts.
  const literal = typeof url === 'string' && /^ws:\/\/(?:127\.0\.0\.1|localhost):([1-9][0-9]{0,4})\/?$/.exec(url);
  if (literal && literal[0] === url && Number(literal[1]) <= 65535) return url.endsWith('/') ? url : `${url}/`;
  let address;
  try { address = new URL(url); } catch { throw new Error('INVALID_URL'); }
  if (address.protocol !== 'ws:' || !['127.0.0.1', 'localhost'].includes(address.hostname) ||
      address.username || address.password || address.search || address.hash) throw new Error('LOOPBACK_WEBSOCKET_REQUIRED');
  return address.href;
}

export function createLiveAgent({controller, sessionId, canvasId, WebSocket: Socket = globalThis.WebSocket,
  onState = () => {}, reconnectDelay = 1000, newGeneration = fresh, atomicPatch = true}) {
  if (!controller || !sessionId || !canvasId || !Socket) throw new Error('INVALID_AGENT_OPTIONS');
  let socket, timer, epoch = 0, granted = false, connectionId, pending = Promise.resolve();
  let outstanding = 0, basisRequired = true, state = 'stopped';
  const report = next => { state = next; try { onState(next); } catch {} };
  const stop = () => {
    granted = false; epoch++; clearTimeout(timer); timer = undefined; connectionId = undefined;
    const old = socket; socket = undefined; if (old) old.close(); report('stopped');
  };
  const start = ({url, token}) => {
    if (granted) throw new Error('ALREADY_STARTED');
    const address = loopbackAddress(url);
    if (typeof token !== 'string' || !token) throw new Error('TOKEN_REQUIRED');
    granted = true; basisRequired = true;
    const disconnected = () => {
      if (reconnectDelay === null) { granted = false; report('disconnected'); }
      else { timer = setTimeout(connect, reconnectDelay); report('reconnecting'); }
    };
    const connect = () => {
      if (!granted) return;
      const thisEpoch = ++epoch, generation = newGeneration();
      let ws;
      try { ws = new Socket(address); } catch { disconnected(); return; }
      socket = ws; connectionId = undefined; report('connecting');
      const current = () => granted && epoch === thisEpoch && socket === ws;
      const live = () => current() && ws.readyState === 1;
      const disconnect = () => {
        if (!current()) return;
        clearTimeout(registrationTimer); socket = undefined; connectionId = undefined; basisRequired = true;
        ws.close(); disconnected();
      };
      let registrationTimer = setTimeout(() => { if (current() && !connectionId) disconnect(); }, 5000);
      let rateWindow = Date.now(), requests = 0;
      const seenIds = new Set();
      let capabilities = [];
      ws.onopen = () => {
        const register = info => {
          if (!live()) return;
          capabilities = METHODS.filter(name => name !== 'scene.screenshot' || typeof controller.exportImage === 'function');
          if (atomicPatch && info?.features?.scenePatchAtomic === 1 && typeof controller.applyScenePatchAtomic === 'function') capabilities.push('scene.patchAtomic');
          ws.send(JSON.stringify({jsonrpc:'2.0', id:'register', method:'session.register',
            params:{protocol:'axiom-live/1', token, sessionId, canvasId, generation, capabilities}}));
        };
        try {
          const info = controller.readBuildInfo?.();
          if (info && typeof info.then === 'function') Promise.resolve(info).then(register, () => register(undefined));
          else register(info);
        } catch { register(undefined); }
      };
      ws.onclose = () => {
        clearTimeout(registrationTimer);
        if (!current()) return;
        socket = undefined; connectionId = undefined; basisRequired = true;
        disconnected();
      };
      ws.onerror = () => { if (current()) disconnect(); };
      ws.onmessage = event => {
        if (!live()) return;
        if (typeof event.data !== 'string' || event.data.length > MAX_FRAME || utf8Size(event.data) > MAX_FRAME) { disconnect(); return; }
        let message; try { message = JSON.parse(event.data); } catch { disconnect(); return; }
        if (!connectionId) {
          if (message?.jsonrpc !== '2.0' || message.id !== 'register' || typeof message.result?.connectionId !== 'string' || !message.result.connectionId) { disconnect(); return; }
          connectionId = message.result.connectionId; clearTimeout(registrationTimer); report('connected'); return;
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
