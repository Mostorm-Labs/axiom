// Test-only protocol model. It is intentionally not shipped with the product.
import http from 'node:http';
import {randomUUID} from 'node:crypto';
import {isDeepStrictEqual} from 'node:util';
import {WebSocketServer, WebSocket} from 'ws';

const error = (code, message) => Object.assign(new Error(message), {code});
const key = target => JSON.stringify([target.sessionId, target.canvasId]);
const writes = new Set(['scene.import', 'scene.patch', 'scene.patchAtomic']);
export async function createHarness({token, origin}) {
  const httpServer = http.createServer();
  const wss = new WebSocketServer({noServer: true});
  const peers = new Map(), sockets = new Set(), revoked = new Set();
  httpServer.on('upgrade', (req, socket, head) => {
    if (req.headers.origin !== origin) { socket.destroy(); return; }
    wss.handleUpgrade(req, socket, head, ws => wss.emit('connection', ws));
  });
  function rejectPending(peer) {
    for (const entry of peer.pending.values()) entry.reject(error(entry.write ? -32006 : -32002, entry.write ? 'WRITE_OUTCOME_UNKNOWN' : 'TARGET_UNAVAILABLE'));
    peer.pending.clear();
  }
  wss.on('connection', ws => {
    sockets.add(ws);
    let peer;
    const deadline = setTimeout(() => ws.terminate(), 5000);
    ws.on('error', () => {});
    ws.on('close', () => {
      clearTimeout(deadline); sockets.delete(ws);
      if (peer) { if (peers.get(key(peer.target)) === peer) peers.delete(key(peer.target)); rejectPending(peer); }
    });
    ws.on('message', data => {
      let message; try { message = JSON.parse(data); } catch { ws.terminate(); return; }
      if (!peer) {
        const p = message.params;
        if (message.jsonrpc !== '2.0' || message.method !== 'session.register' || p?.protocol !== 'axiom-live/1' || p.token !== token || !p.sessionId || !p.canvasId || !p.generation || !Array.isArray(p.capabilities) || revoked.has(key(p))) { ws.terminate(); return; }
        clearTimeout(deadline);
        const target = {sessionId: p.sessionId, canvasId: p.canvasId, connectionId: randomUUID()};
        const previous = peers.get(key(target));
        if (previous) { rejectPending(previous); previous.ws.terminate(); }
        peer = {target, ws, pending: new Map(), capabilities: new Set(p.capabilities)};
        peers.set(key(target), peer);
        ws.send(JSON.stringify({jsonrpc: '2.0', id: message.id, result: {connectionId: target.connectionId}}));
        return;
      }
      const pending = peer.pending.get(message.id);
      if (!pending) return;
      peer.pending.delete(message.id);
      if (message.error) pending.reject(error(message.error.code, message.error.message));
      else { if(pending.method==='scene.read') peer.basis=structuredClone(message.result?.basis); pending.resolve(message.result); }
    });
  });
  await new Promise(resolve => httpServer.listen(0, '127.0.0.1', resolve));
  function get(target) {
    const peer = peers.get(key(target));
    if (!peer || peer.target.connectionId !== target.connectionId || peer.ws.readyState !== WebSocket.OPEN) throw error(-32002, 'TARGET_UNAVAILABLE');
    return peer;
  }
  return {
    url: `ws://127.0.0.1:${httpServer.address().port}/`,
    targets: () => [...peers.values()].map(peer => ({...peer.target})),
    call(target, method, args = {}) {
      const peer = get(target);
      if (!peer.capabilities.has(method)) throw error(-32003, 'UNSUPPORTED');
      if (peer.pending.size) throw error(-32007, 'LIVE_BUSY_NOT_DISPATCHED');
      if (writes.has(method) && !peer.basis) throw error(-32007, 'LIVE_READ_REQUIRED_NOT_DISPATCHED');
      if (writes.has(method) && !isDeepStrictEqual(peer.basis,args.basis)) throw error(-32007, 'LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
      const id = randomUUID();
      return new Promise((resolve, reject) => {
        if(writes.has(method)||method==='scene.read') peer.basis=undefined;
        peer.pending.set(id, {resolve, reject, write: writes.has(method), method});
        peer.ws.send(JSON.stringify({jsonrpc: '2.0', id, method, params: {...args, target}}));
      });
    },
    revoke(target) { const peer = get(target); revoked.add(key(target)); peers.delete(key(target)); rejectPending(peer); peer.ws.terminate(); },
    async close() { for (const socket of sockets) socket.terminate(); await new Promise(resolve => httpServer.close(resolve)); wss.close(); },
  };
}
