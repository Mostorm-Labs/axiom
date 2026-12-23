// Host-side lifecycle only. The injected P0 agent owns protocol and SDK calls.
// This module does not enable networking until the host calls grantLoopback.
export function createWindowsLiveHost({createAgent, newId, WebSocket, onState = () => {}}) {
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
  const grantLoopback = async ({controller, url, token}) => {
    if (current || granting) throw new Error('ALREADY_GRANTED');
    let address;
    try { address = new URL(url); } catch { throw new Error('INVALID_URL'); }
    if (address.protocol !== 'ws:' || !['127.0.0.1', 'localhost'].includes(address.hostname) ||
        address.username || address.password || address.search || address.hash) throw new Error('LOOPBACK_WEBSOCKET_REQUIRED');
    if (typeof token !== 'string' || !token) throw new Error('TOKEN_REQUIRED');
    if (!controller || typeof controller.exportSceneJson !== 'function' ||
        typeof controller.importSceneJson !== 'function' || typeof controller.applyScenePatch !== 'function')
      throw new Error('CONTROLLER_UNSUPPORTED');
    granting = true;
    try {
      const startEpoch = epoch;
      let info;
      try { info = await controller.readBuildInfo?.(); } catch { /* Fail closed for optional capabilities. */ }
      if (epoch !== startEpoch) throw new Error('GRANT_CANCELLED');
      const filtered = Object.create(controller);
      Object.defineProperty(filtered,'exportImage',{value:info?.features?.imageExport === 1 &&
        typeof controller.exportImage === 'function' ? (...args) => controller.exportImage(...args) : undefined});
      const sessionId = newId(), canvasId = newId();
      if (![sessionId, canvasId].every(value => typeof value === 'string' && value.length > 0 && value.length <= 128))
        throw new Error('INVALID_ID');
      const generation = ++epoch;
      let agent;
      agent = createAgent({controller:filtered, sessionId, canvasId, WebSocket, newGeneration: newId,
        onState: next => { if (agent && current === agent && epoch === generation) report(next); }});
      if (!agent || typeof agent.start !== 'function' || typeof agent.stop !== 'function') throw new Error('INVALID_AGENT');
      current = agent;
      try { agent.start({url, token}); }
      catch (error) { revoke(); throw error; }
    } finally {granting = false;}
  };
  return Object.freeze({grantLoopback, revoke, boardChanged: revoke, close: revoke,
    get state() { return state; }, get target() { return current?.target ?? null; }});
}
