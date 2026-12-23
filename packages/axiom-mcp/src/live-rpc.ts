import { createServer, type Server } from 'node:http';
import { randomUUID, timingSafeEqual } from 'node:crypto';
import { isDeepStrictEqual } from 'node:util';
import { WebSocket, WebSocketServer } from 'ws';

const methods = new Set(['scene.read', 'scene.import', 'scene.patch', 'scene.screenshot', 'scene.patchAtomic']);
const writes = new Set(['scene.import', 'scene.patch', 'scene.patchAtomic']);
const MAX_MESSAGE = 12 * 1024 * 1024;
const REQUEST_TIMEOUT = 15000;
export type Target = { sessionId: string; canvasId: string; connectionId: string };
type Canvas = { target: Target; capabilities: string[]; sessionName?: string; canvasName?: string };
type Pending = { resolve: (value: any) => void; reject: (error: Error) => void; timer: NodeJS.Timeout; write: boolean; method: string; timedOut: boolean };
type Peer = { ws: WebSocket; target: Target; capabilities: Set<string>; sessionName?: string; canvasName?: string; pending: Map<string, Pending>; revoked: boolean; basis?: unknown };
const validId = (value: unknown): value is string => typeof value === 'string' && value.length > 0 && value.length <= 256;
const validName = (value: unknown): value is string | undefined => value === undefined || typeof value === 'string' && value.length <= 256;
const key = (target: Pick<Target, 'sessionId'|'canvasId'>) => JSON.stringify([target.sessionId, target.canvasId]);
const failure = (code: string) => new Error(code);

/** Private local transport: no SDK state is owned or persisted here. */
export class LiveRpcServer {
  private readonly http: Server;
  private readonly sockets = new WebSocketServer({ noServer: true, maxPayload: MAX_MESSAGE, perMessageDeflate: false });
  private readonly peers = new Map<string, Peer>();
  private readonly revoked = new Set<string>();
  private readonly connections = new Set<WebSocket>();
  private stopped = false;
  private requestWindow = Date.now();
  private requestCount = 0;
  constructor(private readonly token: string, private readonly origins: Set<string>, private readonly readOnly = false, private readonly requestTimeout = REQUEST_TIMEOUT) {
    if (Buffer.byteLength(token) < 32 || origins.size === 0 || !Number.isSafeInteger(requestTimeout) || requestTimeout < 1) throw failure('LIVE_CONFIG_INVALID');
    this.http = createServer((_req, res) => { res.writeHead(404); res.end(); });
    this.http.on('upgrade', (req, socket, head) => {
      if (this.stopped || req.url !== '/' || !req.headers.origin || !this.origins.has(req.headers.origin) || this.connections.size >= 16) {
        socket.write('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n'); socket.destroy(); return;
      }
      this.sockets.handleUpgrade(req, socket, head, ws => this.accept(ws));
    });
  }
  async listen(port: number): Promise<number> {
    if (!Number.isInteger(port) || port < 0 || port > 65535) throw failure('LIVE_CONFIG_INVALID');
    await new Promise<void>((resolve, reject) => { this.http.once('error', reject); this.http.listen(port, '127.0.0.1', () => { this.http.off('error', reject); resolve(); }); });
    const address = this.http.address();
    if (!address || typeof address === 'string') throw failure('LIVE_LISTEN_FAILED');
    return address.port;
  }
  private accept(ws: WebSocket) {
    this.connections.add(ws);
    let peer: Peer | undefined;
    let count = 0, windowStart = Date.now();
    const deadline = setTimeout(() => ws.terminate(), 5000);
    ws.on('error', () => {});
    ws.on('close', () => {
      clearTimeout(deadline); this.connections.delete(ws);
      if (!peer) return;
      if (this.peers.get(key(peer.target)) === peer) this.peers.delete(key(peer.target));
      this.rejectPending(peer);
    });
    ws.on('message', (bytes, binary) => {
      if (Date.now() - windowStart >= 1000) { count = 0; windowStart = Date.now(); }
      if (binary || ++count > 100) { ws.terminate(); return; }
      let message: any;
      try { message = JSON.parse(bytes.toString()); } catch { ws.terminate(); return; }
      if (!message || Array.isArray(message) || message.jsonrpc !== '2.0') { ws.terminate(); return; }
      if (!peer) {
        const p = message.params;
        const supplied = typeof p?.token === 'string' ? Buffer.from(p.token) : Buffer.alloc(0);
        const expected = Buffer.from(this.token);
        if (message.method !== 'session.register' || !(typeof message.id === 'string' || Number.isSafeInteger(message.id)) ||
            p?.protocol !== 'axiom-live/1' || supplied.length !== expected.length || !timingSafeEqual(supplied, expected) ||
            !validId(p.sessionId) || !validId(p.canvasId) || !validId(p.generation) || !validName(p.sessionName) || !validName(p.canvasName) ||
            !Array.isArray(p.capabilities) || p.capabilities.length > methods.size ||
            !p.capabilities.every((m: unknown) => typeof m === 'string' && methods.has(m))) { ws.terminate(); return; }
        clearTimeout(deadline);
        const target = { sessionId: p.sessionId, canvasId: p.canvasId, connectionId: randomUUID() };
        if (this.revoked.has(key(target))) { ws.terminate(); return; }
        const previous = this.peers.get(key(target));
        if (previous) { previous.revoked = true; this.rejectPending(previous); previous.ws.terminate(); }
        peer = { ws, target, capabilities: new Set(p.capabilities), sessionName: p.sessionName, canvasName: p.canvasName, pending: new Map(), revoked: false };
        this.peers.set(key(target), peer);
        ws.send(JSON.stringify({jsonrpc:'2.0',id:message.id,result:{connectionId:target.connectionId}}));
        return;
      }
      if (typeof message.id !== 'string' || message.method !== undefined ||
          (Object.hasOwn(message,'result') === Object.hasOwn(message,'error'))) { ws.terminate(); return; }
      const pending = peer.pending.get(message.id);
      if (!pending) return;
      peer.pending.delete(message.id); clearTimeout(pending.timer);
      if (pending.timedOut) return;
      if (message.error) {
        // Agent error text is untrusted; never forward credentials or arbitrary payloads.
        pending.reject(failure(pending.write ? 'LIVE_WRITE_OUTCOME_UNKNOWN' : 'LIVE_AGENT_ERROR'));
      } else {
        if (pending.method === 'scene.read') {
          const basis = message.result?.basis;
          peer.basis = basis && typeof basis === 'object' && !Array.isArray(basis) ? structuredClone(basis) : undefined;
        }
        pending.resolve(message.result);
      }
    });
  }
  private rejectPending(peer: Peer) {
    for (const item of peer.pending.values()) { clearTimeout(item.timer); if (!item.timedOut) item.reject(failure(item.write ? 'LIVE_WRITE_OUTCOME_UNKNOWN' : 'LIVE_TARGET_UNAVAILABLE')); }
    peer.pending.clear();
  }
  targets(): Target[] { return [...this.peers.values()].filter(p => !p.revoked).map(p => ({...p.target})); }
  sessions(): {sessionId: string; canvases: Canvas[]}[] {
    const sessions = new Map<string, Canvas[]>();
    for (const peer of this.peers.values()) {
      if (peer.revoked || peer.ws.readyState !== WebSocket.OPEN) continue;
      let canvases = sessions.get(peer.target.sessionId);
      if (!canvases) { canvases = []; sessions.set(peer.target.sessionId, canvases); }
      canvases.push({target:{...peer.target}, capabilities:[...peer.capabilities],
        ...(peer.sessionName === undefined ? {} : {sessionName:peer.sessionName}),
        ...(peer.canvasName === undefined ? {} : {canvasName:peer.canvasName})});
    }
    return [...sessions].map(([sessionId, canvases]) => ({sessionId, canvases}));
  }
  select(target: Target): Target { return {...this.getPeer(target).target}; }
  revoke(target: Target): void {
    const peer = this.getPeer(target);
    peer.revoked = true; this.revoked.add(key(target)); this.peers.delete(key(target)); this.rejectPending(peer); peer.ws.terminate();
  }
  private getPeer(target: Target): Peer {
    if (!target || !validId(target.sessionId) || !validId(target.canvasId) || !validId(target.connectionId)) throw failure('LIVE_TARGET_INVALID');
    const peer = this.peers.get(key(target));
    if (!peer || peer.revoked || peer.target.connectionId !== target.connectionId || peer.ws.readyState !== WebSocket.OPEN) throw failure('LIVE_TARGET_UNAVAILABLE');
    return peer;
  }
  call(target: Target, method: string, args: Record<string, unknown> = {}): Promise<any> {
    if (Date.now() - this.requestWindow >= 1000) { this.requestWindow = Date.now(); this.requestCount = 0; }
    if (++this.requestCount > 100) throw failure('LIVE_LIMIT_EXCEEDED');
    const peer = this.getPeer(target);
    if (!methods.has(method) || !peer.capabilities.has(method)) throw failure('LIVE_CAPABILITY_UNSUPPORTED');
    if (this.readOnly && writes.has(method)) throw failure('LIVE_ACCESS_DENIED');
    if (peer.pending.size) throw failure('LIVE_BUSY_NOT_DISPATCHED');
    if (writes.has(method) && peer.basis === undefined) throw failure('LIVE_READ_REQUIRED_NOT_DISPATCHED');
    if (writes.has(method) && !isDeepStrictEqual(peer.basis, args.basis)) throw failure('LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
    const id = randomUUID();
    const data = JSON.stringify({jsonrpc:'2.0',id,method,params:{...args,target:peer.target}});
    if (Buffer.byteLength(data) > MAX_MESSAGE) throw failure('LIVE_LIMIT_EXCEEDED');
    return new Promise((resolve, reject) => {
      const write = writes.has(method);
      if (write || method === 'scene.read') peer.basis = undefined;
      const timer = setTimeout(() => {
        const pending = peer.pending.get(id);
        if (!pending) return;
        pending.timedOut = true;
        // Keep the in-flight slot until a late response or connection close.
        reject(failure(write ? 'LIVE_WRITE_OUTCOME_UNKNOWN' : 'LIVE_TIMEOUT'));
      }, this.requestTimeout);
      peer.pending.set(id, {resolve,reject,timer,write,method,timedOut:false});
      const failedSend = () => {
        const pending = peer.pending.get(id);
        if (!pending) return;
        peer.pending.delete(id); clearTimeout(timer);
        if (!pending.timedOut) reject(failure(write ? 'LIVE_WRITE_OUTCOME_UNKNOWN' : 'LIVE_TARGET_UNAVAILABLE'));
        peer.ws.terminate();
      };
      try { peer.ws.send(data, error => { if (error) failedSend(); }); } catch { failedSend(); }
    });
  }
  async close(): Promise<void> {
    this.stopped = true;
    for (const peer of this.peers.values()) { peer.revoked = true; this.rejectPending(peer); }
    this.peers.clear(); for (const ws of this.connections) ws.terminate();
    await new Promise<void>(resolve => this.http.close(() => resolve()));
    this.sockets.close();
  }
}
