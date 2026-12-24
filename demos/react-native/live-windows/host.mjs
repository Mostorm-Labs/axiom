// Host-side lifecycle only. The injected P0 agent owns protocol and SDK calls.
// This module does not enable networking until the host calls grantLoopback.
export function createWindowsLiveHost({createAgent, newId, WebSocket, onState = () => {}, onWrite}) {
  if (typeof createAgent !== 'function' || typeof newId !== 'function' ||
      typeof WebSocket !== 'function' || typeof onState !== 'function') throw new Error('INVALID_HOST_OPTIONS');
  let current, granting = false, epoch = 0, state = 'stopped';
  const report = value => { state = value; try { onState(value); } catch {} };
  const revoke = () => {
    const previous = current;
    current = undefined;
    ++epoch;
    try { previous?.stop(); } finally { report('stopped'); }
  };
  const grantLoopback = async ({controller, url, token, isCurrent}) => {
    if (current || granting) throw new Error('ALREADY_GRANTED');
    const address = typeof url === 'string' && /^ws:\/\/(?:127\.0\.0\.1|localhost):([1-9][0-9]{0,4})\/?$/.exec(url);
    if (!address || address[0] !== url || Number(address[1]) > 65535) throw new Error('LOOPBACK_WEBSOCKET_REQUIRED');
    if (typeof token !== 'string' || !token) throw new Error('TOKEN_REQUIRED');
    if (!controller || typeof controller.exportSceneJson !== 'function' ||
        typeof controller.importSceneJson !== 'function' || typeof controller.applyScenePatch !== 'function')
      throw new Error('CONTROLLER_UNSUPPORTED');
    granting = true;
    try {
      const generation = ++epoch;
      const guard = () => {
        if (epoch === generation && isCurrent && isCurrent() !== true) revoke();
        if (epoch !== generation) throw new Error('GRANT_CANCELLED');
      };
      guard();
      const mount = isCurrent ? await controller.readState() : undefined;
      if (isCurrent && (!mount?.surface?.available || !mount.documentId || !mount.target)) throw new Error('LIVE_BOARD_UNAVAILABLE');
      let info;
      try { info = await controller.readBuildInfo?.(); } catch { /* Fail closed for optional capabilities. */ }
      guard();
      const filtered = Object.create(controller);
      for (const method of ['exportSceneJson','importSceneJson','applyScenePatch','applyScenePatchAtomic','exportImage']) {
        const supported = typeof controller[method] === 'function' && (method !== 'exportImage' || info?.features?.imageExport === 1);
        Object.defineProperty(filtered,method,{value:supported ? async (...args) => {
          guard();
          if (mount) {
            let state;
            try { state = await controller.readState(); }
            catch (error) { if (epoch === generation) revoke(); throw error; }
            guard();
            if (!state.surface.available || state.documentId !== mount.documentId ||
                ['runtimeEpoch','viewId','viewEpoch','attachmentEpoch'].some(key => state.target[key] !== mount.target[key])) {
              revoke();
              throw new Error('LIVE_BOARD_UNAVAILABLE');
            }
          }
          const write = method === 'applyScenePatch' || method === 'applyScenePatchAtomic' || method === 'importSceneJson';
          const finish = write ? onWrite?.() : undefined;
          let success = false;
          try {
            const result = await controller[method](...args);
            guard();
            success = result?.status === 'applied';
            return result;
          } finally { finish?.(success); }
        } : undefined});
      }
      const sessionId = await newId(), canvasId = await newId();
      guard();
      if (![sessionId, canvasId].every(value => typeof value === 'string' && value.length > 0 && value.length <= 128))
        throw new Error('INVALID_ID');
      let agent;
      agent = createAgent({controller:filtered, sessionId, canvasId, WebSocket, newGeneration: newId,
        onState: next => { if (agent && current === agent && epoch === generation) report(next); }});
      if (!agent || typeof agent.start !== 'function' || typeof agent.stop !== 'function') throw new Error('INVALID_AGENT');
      current = agent;
      try { agent.start({url: url.endsWith('/') ? url : `${url}/`, token}); }
      catch (error) { revoke(); throw error; }
    } finally {granting = false;}
  };
  return Object.freeze({grantLoopback, revoke, boardChanged: revoke, close: revoke,
    get state() { return state; }, get target() { return current?.target ?? null; }});
}
