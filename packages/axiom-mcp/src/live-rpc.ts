import { createServer, type Server } from 'node:http';
import { createHmac, randomUUID, timingSafeEqual } from 'node:crypto';
import { isDeepStrictEqual } from 'node:util';
import { WebSocket, WebSocketServer } from 'ws';

const methods = new Set(['scene.read', 'scene.import', 'scene.patch', 'scene.screenshot', 'scene.patchAtomic', 'document.basis', 'document.createShape', 'document.transform', 'document.managedInfo', 'document.managedSave']);
const writes = new Set(['scene.import', 'scene.patch', 'scene.patchAtomic', 'document.createShape', 'document.transform', 'document.managedSave']);
const MAX_MESSAGE = 12 * 1024 * 1024;
const REQUEST_TIMEOUT = 15000;
const rnwNonce = (value: unknown): value is string => typeof value === 'string' && /^[a-f0-9]{32}$/.test(value);
export type Target = { sessionId: string; canvasId: string; connectionId: string };
type Canvas = { target: Target; capabilities: string[]; sessionName?: string; canvasName?: string };
export type TrustedAction = 'register' | 'read' | 'write';
export type TrustedTransportPolicy = {
  resolve(handle: object): {peerId: string; socket: WebSocket} | null;
  isLive(handle: object): boolean;
  authorize(handle: object, board: {sessionId: string; canvasId: string}, action: TrustedAction): boolean;
};
export type TrustedRegistration = {sessionId: string; canvasId: string; generation: string; capabilities: string[]; sessionName?: string; canvasName?: string};
type Pending = { resolve: (value: any) => void; reject: (error: Error) => void; timer: NodeJS.Timeout; write: boolean; method: string; timedOut: boolean };
type Peer = { ws: WebSocket; target: Target; capabilities: Set<string>; sessionName?: string; canvasName?: string; pending: Map<string, Pending>; revoked: boolean; ready?: boolean; basis?: unknown; basisKind?: string; trusted?: {handle: object; peerId: string; policy: TrustedTransportPolicy} };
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
  private readonly trustedOwners = new Map<string, string>();
  private readonly trustedHandles = new Map<object, Peer>();
  private readonly trustedHandshakes = new Map<object, {abort: () => void; socket: WebSocket; peerId: string}>();
  private trustedEnabled = false;
  private stopped = false;
  private requestWindow = Date.now();
  private requestCount = 0;
  constructor(private readonly token: string, private readonly origins: Set<string>, private readonly readOnly = false,
              private readonly requestTimeout = REQUEST_TIMEOUT, requireRnwProof = false) {
    if (Buffer.byteLength(token) < 32 || origins.size === 0 || !Number.isSafeInteger(requestTimeout) || requestTimeout < 1) throw failure('LIVE_CONFIG_INVALID');
    if (requireRnwProof) {
      this.sockets.on('headers', (headers, request) => {
        const nonce = request.headers['x-axiom-rnw-nonce'];
        if (rnwNonce(nonce)) {
          const proof = createHmac('sha256', token).update(`axiom-rnw-live/1:${nonce}`).digest('hex');
          headers.push(`X-Axiom-RNW-Proof: ${proof}`);
        }
      });
    }
    this.http = createServer((_req, res) => { res.writeHead(404); res.end(); });
    this.http.on('upgrade', (req, socket, head) => {
      if (this.stopped || req.url !== '/' || !req.headers.origin || !this.origins.has(req.headers.origin) ||
          (requireRnwProof && !rnwNonce(req.headers['x-axiom-rnw-nonce'])) || this.connections.size >= 16) {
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
  private accept(ws: WebSocket, registered?: Peer) {
    this.connections.add(ws);
    let peer: Peer | undefined = registered;
    let count = 0, windowStart = Date.now();
    const deadline = registered ? undefined : setTimeout(() => ws.terminate(), 5000);
    ws.on('error', () => {});
    ws.on('close', () => {
      clearTimeout(deadline); this.connections.delete(ws);
      if (!peer) return;
      if (this.peers.get(key(peer.target)) === peer) this.peers.delete(key(peer.target));
      if (peer.trusted && this.trustedHandles.get(peer.trusted.handle) === peer) this.trustedHandles.delete(peer.trusted.handle);
      this.rejectPending(peer);
    });
    ws.on('message', (bytes, binary) => {
      if (Date.now() - windowStart >= 1000) { count = 0; windowStart = Date.now(); }
      const length = Array.isArray(bytes) ? bytes.reduce((n, part) => n + part.byteLength, 0) : bytes.byteLength;
      if (binary || length > MAX_MESSAGE || ++count > 100) { ws.terminate(); return; }
      let message: any;
      try { message = JSON.parse(bytes.toString()); } catch { ws.terminate(); return; }
      if (!message || Array.isArray(message) || message.jsonrpc !== '2.0') { ws.terminate(); return; }
      if (peer && peer.ready === false) { this.dropTrusted(peer); return; }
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
        if (this.revoked.has(key(target)) || this.trustedOwners.has(key(target))) { ws.terminate(); return; }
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
      if (!this.trustedAllowed(peer, writes.has(pending.method) ? 'write' : 'read')) {
        pending.reject(failure(pending.write ? 'LIVE_WRITE_OUTCOME_UNKNOWN' : 'LIVE_TARGET_UNAVAILABLE'));
        return;
      }
      if (message.error) {
        // Agent error text is untrusted; never forward credentials or arbitrary payloads.
        pending.reject(failure(pending.write ? 'LIVE_WRITE_OUTCOME_UNKNOWN' : 'LIVE_AGENT_ERROR'));
      } else {
        if (pending.method === 'scene.read' || pending.method === 'document.basis') {
          const basis = message.result?.basis;
          peer.basis = basis && typeof basis === 'object' && !Array.isArray(basis) ? structuredClone(basis) : undefined;
          peer.basisKind = peer.basis === undefined ? undefined : pending.method;
        }
        pending.resolve(message.result);
      }
    });
  }
  private rejectPending(peer: Peer) {
    for (const item of peer.pending.values()) { clearTimeout(item.timer); if (!item.timedOut) item.reject(failure(item.write ? 'LIVE_WRITE_OUTCOME_UNKNOWN' : 'LIVE_TARGET_UNAVAILABLE')); }
    peer.pending.clear();
  }
  private trustedAllowed(peer: Peer, action: TrustedAction): boolean {
    if (!peer.trusted) return true;
    const {handle, peerId, policy} = peer.trusted;
    try {
      const verified = policy.resolve(handle);
      return verified?.peerId === peerId && verified.socket === peer.ws && policy.isLive(handle) === true &&
        policy.authorize(handle, {sessionId:peer.target.sessionId,canvasId:peer.target.canvasId}, 'register') === true &&
        (action === 'register' || policy.authorize(handle, {sessionId:peer.target.sessionId,canvasId:peer.target.canvasId}, action) === true);
    } catch { return false; }
  }
  private dropTrusted(peer: Peer): void {
    if (!peer.trusted) return;
    peer.revoked = true;
    if (this.peers.get(key(peer.target)) === peer) this.peers.delete(key(peer.target));
    if (this.trustedHandles.get(peer.trusted.handle) === peer) this.trustedHandles.delete(peer.trusted.handle);
    this.rejectPending(peer); peer.ws.terminate();
  }
  targets(): Target[] { return [...this.peers.values()].filter(p => !p.revoked && p.ready !== false && p.ws.readyState === WebSocket.OPEN && this.trustedAllowed(p, 'read')).map(p => ({...p.target})); }
  sessions(): {sessionId: string; canvases: Canvas[]}[] {
    const sessions = new Map<string, Canvas[]>();
    for (const peer of this.peers.values()) {
      if (peer.revoked || peer.ready === false || peer.ws.readyState !== WebSocket.OPEN || !this.trustedAllowed(peer, 'read')) continue;
      let canvases = sessions.get(peer.target.sessionId);
      if (!canvases) { canvases = []; sessions.set(peer.target.sessionId, canvases); }
      canvases.push({target:{...peer.target}, capabilities:[...peer.capabilities],
        ...(peer.sessionName === undefined ? {} : {sessionName:peer.sessionName}),
        ...(peer.canvasName === undefined ? {} : {canvasName:peer.canvasName})});
    }
    return [...sessions].map(([sessionId, canvases]) => ({sessionId, canvases}));
  }
  select(target: Target): Target {
    const peer = this.getPeer(target);
    if (!this.trustedAllowed(peer, 'read')) throw failure('LIVE_TARGET_UNAVAILABLE');
    return {...peer.target};
  }
  /** Host-only opt-in; the policy is the trust boundary, never an RPC input. */
  enableTrustedTransport(policy: TrustedTransportPolicy) {
    if (this.stopped || this.trustedEnabled || typeof policy?.resolve !== 'function' ||
        typeof policy?.isLive !== 'function' || typeof policy?.authorize !== 'function') throw failure('LIVE_CONFIG_INVALID');
    this.trustedEnabled = true;
    let active = true;
    const handshakes = this.trustedHandshakes;
    const disconnect = (handle: object) => { handshakes.get(handle)?.abort(); const peer = this.trustedHandles.get(handle); if (peer) this.dropTrusted(peer); };
    const registerInternal = (handle: object, registration: TrustedRegistration, staged: boolean): Target => {
      if (!active || this.stopped) throw failure('LIVE_TARGET_UNAVAILABLE');
      if (!staged && handshakes.has(handle)) throw failure('LIVE_TARGET_UNAVAILABLE');
      if (!handle || typeof handle !== 'object' || !registration || typeof registration !== 'object' || Array.isArray(registration) ||
          Object.keys(registration).some(k => !['sessionId','canvasId','generation','capabilities','sessionName','canvasName'].includes(k)) ||
          !validId(registration.sessionId) || !validId(registration.canvasId) || !validId(registration.generation) ||
          !validName(registration.sessionName) || !validName(registration.canvasName) ||
          !Array.isArray(registration.capabilities) || registration.capabilities.length > methods.size ||
          !registration.capabilities.every(m => typeof m === 'string' && methods.has(m))) throw failure('LIVE_TARGET_INVALID');
      let verified: ReturnType<TrustedTransportPolicy['resolve']>;
      const board = {sessionId:registration.sessionId, canvasId:registration.canvasId};
      try {
        verified = policy.resolve(handle);
        if (!verified || !validId(verified.peerId) || !verified.socket || typeof verified.socket.on !== 'function' ||
            typeof verified.socket.send !== 'function' || typeof verified.socket.terminate !== 'function' || verified.socket.readyState !== WebSocket.OPEN ||
            policy.isLive(handle) !== true || policy.authorize(handle, {...board}, 'register') !== true) throw failure('LIVE_TARGET_UNAVAILABLE');
      } catch { throw failure('LIVE_TARGET_UNAVAILABLE'); }
      const {peerId, socket} = verified;
      const boardKey = key(board), owner = this.trustedOwners.get(boardKey), previous = this.peers.get(boardKey);
      if (this.revoked.has(boardKey) || owner !== undefined && owner !== peerId ||
          previous && (!previous.trusted || previous.trusted.peerId !== peerId) ||
          this.trustedHandles.has(handle) || this.connections.has(socket) || this.connections.size >= 16) throw failure('LIVE_TARGET_UNAVAILABLE');
      const target = {...board,connectionId:randomUUID()};
      const peer: Peer = {ws:socket,target,capabilities:new Set(registration.capabilities),sessionName:registration.sessionName,
        canvasName:registration.canvasName,pending:new Map(),revoked:false,ready:!staged,trusted:{handle,peerId,policy}};
      if (previous) this.dropTrusted(previous);
      this.trustedOwners.set(boardKey, peerId);
      this.peers.set(boardKey, peer); this.trustedHandles.set(handle, peer); this.accept(socket, peer);
      return {...target};
    };
    const register = (handle: object, registration: TrustedRegistration): Target => registerInternal(handle, registration, false);
    const beginRegistration = (handle: object, options: {timeoutMs?: number; onRegistered?: (target: Target) => void} = {}): void => {
      const timeout = options.timeoutMs ?? 5000;
      if (!active || this.stopped || !handle || typeof handle !== 'object' || !Number.isSafeInteger(timeout) || timeout < 1 || timeout > 30000 ||
          options.onRegistered !== undefined && typeof options.onRegistered !== 'function' || handshakes.has(handle) || this.trustedHandles.has(handle)) throw failure('LIVE_TARGET_UNAVAILABLE');
      let socket: WebSocket, peerId: string;
      try {
        const verified = policy.resolve(handle);
        if (!verified || !validId(verified.peerId) || !verified.socket || typeof verified.socket.on !== 'function' || typeof verified.socket.off !== 'function' ||
            typeof verified.socket.send !== 'function' || typeof verified.socket.terminate !== 'function' || verified.socket.readyState !== WebSocket.OPEN ||
            policy.isLive(handle) !== true || this.connections.has(verified.socket) || [...handshakes.values()].some(h=>h.socket === verified.socket) ||
            handshakes.size + this.connections.size >= 16) throw failure('LIVE_TARGET_UNAVAILABLE');
        socket = verified.socket; peerId = verified.peerId;
      } catch { throw failure('LIVE_TARGET_UNAVAILABLE'); }
      let finished = false;
      const clean = () => { clearTimeout(timer); socket.off('message', onMessage); socket.off('close', onClose); handshakes.delete(handle); };
      const abort = () => { if (finished) return; finished = true; clean(); socket.terminate(); };
      const onClose = () => { if (!finished) {finished = true; clean();} };
      const onMessage = (bytes: import('ws').RawData, binary: boolean) => {
        if (finished) return;
        const size = Array.isArray(bytes) ? bytes.reduce((n, part) => n + part.byteLength, 0) : bytes.byteLength;
        let frame: any;
        try { if (binary || size > MAX_MESSAGE) throw 0; frame = JSON.parse(bytes.toString()); } catch { abort(); return; }
        const id = frame?.id;
        if (typeof id !== 'string' || id.length < 1 || id.length > 128) { abort(); return; }
        const reject = () => {
          if (finished) return;
          finished = true; clean();
          try { socket.send(JSON.stringify({jsonrpc:'2.0',id,error:{code:-32002,message:'REGISTRATION_REJECTED'}}), () => socket.terminate()); }
          catch { socket.terminate(); }
          socket.close();
        };
        try {
          if (!frame || Array.isArray(frame) || Object.keys(frame).some(k=>!['jsonrpc','id','method','params'].includes(k)) ||
              frame.jsonrpc !== '2.0' || frame.method !== 'session.register' || !frame.params || typeof frame.params !== 'object' || Array.isArray(frame.params) ||
              frame.params.protocol !== 'axiom-live-trusted/1') throw 0;
          const verified = policy.resolve(handle);
          if (verified?.peerId !== peerId || verified.socket !== socket || policy.isLive(handle) !== true) throw 0;
          const {protocol: _protocol, ...registration} = frame.params;
          socket.off('message', onMessage);
          const target = registerInternal(handle, registration, true);
          const peer = this.trustedHandles.get(handle)!;
          socket.send(JSON.stringify({jsonrpc:'2.0',id,result:{protocol:'axiom-live-trusted/1',connectionId:target.connectionId}}), error => {
            if (finished) return;
            if (error || !active || this.stopped || this.trustedHandles.get(handle) !== peer || peer.revoked ||
                socket.readyState !== WebSocket.OPEN || !this.trustedAllowed(peer, 'register')) { abort(); this.dropTrusted(peer); return; }
            finished = true; clean(); peer.ready = true;
            try { options.onRegistered?.({...target}); } catch { this.dropTrusted(peer); }
          });
        } catch { reject(); }
      };
      const timer = setTimeout(abort, timeout);
      handshakes.set(handle, {abort,socket,peerId}); socket.on('error', () => {}); socket.on('close', onClose); socket.on('message', onMessage);
    };
    return Object.freeze({register, beginRegistration, disconnect,
      revokeBoard: (handle: object, target: Target) => {
        const peer = this.trustedHandles.get(handle);
        if (!peer || peer.target.sessionId !== target?.sessionId || peer.target.canvasId !== target?.canvasId || peer.target.connectionId !== target?.connectionId) throw failure('LIVE_TARGET_UNAVAILABLE');
        this.dropTrusted(peer);
      },
      revokeDevice: (peerId: string) => { for (const handshake of [...handshakes.values()]) if (handshake.peerId === peerId) handshake.abort(); for (const peer of [...this.trustedHandles.values()]) if (peer.trusted?.peerId === peerId) this.dropTrusted(peer); },
      close: () => { active = false; for (const handshake of [...handshakes.values()]) handshake.abort(); for (const peer of [...this.trustedHandles.values()]) this.dropTrusted(peer); },
    });
  }
  revoke(target: Target): void {
    const peer = this.getPeer(target);
    peer.revoked = true; this.revoked.add(key(target)); this.peers.delete(key(target)); this.rejectPending(peer); peer.ws.terminate();
  }
  private getPeer(target: Target): Peer {
    if (!target || !validId(target.sessionId) || !validId(target.canvasId) || !validId(target.connectionId)) throw failure('LIVE_TARGET_INVALID');
    const peer = this.peers.get(key(target));
    if (!peer || peer.revoked || peer.ready === false || peer.target.connectionId !== target.connectionId || peer.ws.readyState !== WebSocket.OPEN) throw failure('LIVE_TARGET_UNAVAILABLE');
    if (!this.trustedAllowed(peer, 'register')) { this.dropTrusted(peer); throw failure('LIVE_TARGET_UNAVAILABLE'); }
    return peer;
  }
  call(target: Target, method: string, args: Record<string, unknown> = {}): Promise<any> {
    if (Date.now() - this.requestWindow >= 1000) { this.requestWindow = Date.now(); this.requestCount = 0; }
    if (++this.requestCount > 100) throw failure('LIVE_LIMIT_EXCEEDED');
    const peer = this.getPeer(target);
    if (!this.trustedAllowed(peer, writes.has(method) ? 'write' : 'read')) throw failure('LIVE_TARGET_UNAVAILABLE');
    if (!methods.has(method) || !peer.capabilities.has(method)) throw failure('LIVE_CAPABILITY_UNSUPPORTED');
    if (this.readOnly && writes.has(method)) throw failure('LIVE_ACCESS_DENIED');
    if (peer.pending.size) throw failure('LIVE_BUSY_NOT_DISPATCHED');
    if (writes.has(method) && (peer.basis === undefined || peer.basisKind !== (method.startsWith('document.')?'document.basis':'scene.read'))) throw failure('LIVE_READ_REQUIRED_NOT_DISPATCHED');
    if (writes.has(method) && !isDeepStrictEqual(peer.basis, args.basis)) throw failure('LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
    const id = randomUUID();
    const data = JSON.stringify({jsonrpc:'2.0',id,method,params:{...args,target:peer.target}});
    if (Buffer.byteLength(data) > MAX_MESSAGE) throw failure('LIVE_LIMIT_EXCEEDED');
    const encoded = JSON.parse(data).params;
    if (!encoded || typeof encoded !== 'object' || Array.isArray(encoded) || !isDeepStrictEqual(encoded.target, peer.target)) throw failure('LIVE_TARGET_INVALID');
    // Serialization can invoke user-supplied JS hooks; recheck before dispatch.
    if (this.getPeer(target) !== peer || !this.trustedAllowed(peer, writes.has(method) ? 'write' : 'read')) throw failure('LIVE_TARGET_UNAVAILABLE');
    if (peer.pending.size) throw failure('LIVE_BUSY_NOT_DISPATCHED');
    if (writes.has(method) && (peer.basis === undefined || peer.basisKind !== (method.startsWith('document.')?'document.basis':'scene.read'))) throw failure('LIVE_READ_REQUIRED_NOT_DISPATCHED');
    if (writes.has(method) && !isDeepStrictEqual(peer.basis, encoded.basis)) throw failure('LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
    return new Promise((resolve, reject) => {
      const write = writes.has(method);
      if (write || method === 'scene.read' || method === 'document.basis') {peer.basis = undefined;peer.basisKind = undefined;}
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
    for (const handshake of [...this.trustedHandshakes.values()]) handshake.abort();
    for (const peer of this.peers.values()) { peer.revoked = true; this.rejectPending(peer); }
    this.peers.clear(); this.trustedHandles.clear(); for (const ws of this.connections) ws.terminate();
    await new Promise<void>(resolve => this.http.close(() => resolve()));
    this.sockets.close();
  }
}
