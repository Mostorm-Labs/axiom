// Opt-in, loopback-only mTLS host for the trusted 49 route adapter. The caller
// supplies TLS credentials and an authenticated, durable system-backed store.
import {createServer} from 'node:https';
import {createHash} from 'node:crypto';

const MAX_FRAME = 12 * 1024 * 1024;
const boardKey = ({sessionId,canvasId}) => JSON.stringify([sessionId,canvasId]);
const validId = value => typeof value === 'string' && value.length > 0 && value.length <= 256;
const validBoard = board => board && validId(board.sessionId) && validId(board.canvasId);
const unavailable = () => { throw new Error('PEER_UNAVAILABLE'); };

export async function createLoopbackTlsHost({credentials, store, WebSocketServer, rpc, onPeer,
  onRegistered = () => {}, wireRegistration = false}) {
  if (!credentials?.key || !credentials?.cert || !credentials?.ca ||
      typeof store?.load !== 'function' || typeof store?.save !== 'function' ||
      typeof WebSocketServer !== 'function' || typeof rpc?.enableTrustedTransport !== 'function' ||
      typeof onPeer !== 'function' || typeof onRegistered !== 'function' ||
      typeof wireRegistration !== 'boolean') throw new Error('INVALID_TLS_HOST_OPTIONS');
  const readSnapshot = input => {
    if (!input || input.version !== 1 || !Array.isArray(input.devices)) throw new Error('INVALID_PAIRING_STORE');
    const output = new Map();
    for (const entry of input.devices) {
      if (!entry || !/^[a-f0-9]{64}$/.test(entry.peerId) || !Array.isArray(entry.boards) || output.has(entry.peerId))
        throw new Error('INVALID_PAIRING_STORE');
      const boards = new Set();
      for (const board of entry.boards) {
        if (!validBoard(board) || boards.has(boardKey(board))) throw new Error('INVALID_PAIRING_STORE');
        boards.add(boardKey(board));
      }
      output.set(entry.peerId,boards);
    }
    return output;
  };
  let grants = readSnapshot(await store.load()), closed = false, busy = false;
  const snapshot = map => ({version:1,devices:[...map].map(([peerId,boards]) =>
    ({peerId,boards:[...boards].map(key => { const [sessionId,canvasId] = JSON.parse(key); return {sessionId,canvasId}; })}))});
  const clone = () => new Map([...grants].map(([peer,boards]) => [peer,new Set(boards)]));
  const handles = new WeakMap(), records = new Set();
  const server = createServer({key:credentials.key,cert:credentials.cert,ca:credentials.ca,
    requestCert:true,rejectUnauthorized:true,minVersion:'TLSv1.2'}, (_request,response) => {response.writeHead(404);response.end();});
  const wss = new WebSocketServer({noServer:true,maxPayload:MAX_FRAME,perMessageDeflate:false});
  const get = handle => { const record = handles.get(handle); if (!record || closed || !record.live ||
    !record.tls.authorized || record.socket.readyState !== 1) unavailable(); return record; };
  const policy = Object.freeze({
    resolve(handle) {const record = get(handle); return {peerId:record.peerId,socket:record.socket};},
    isLive(handle) {try {get(handle); return true;} catch {return false;}},
    authorize(handle,board,action) {
      try { const record = get(handle); return ['register','read','write'].includes(action) && validBoard(board) &&
        grants.get(record.peerId)?.has(boardKey(board)) === true; } catch {return false;}
    },
  });
  const adapter = rpc.enableTrustedTransport(policy);
  if (!adapter || ['register','disconnect','revokeDevice','revokeBoard','close'].some(name => typeof adapter[name] !== 'function'))
    throw new Error('INVALID_TRUSTED_ADAPTER');
  if (wireRegistration && typeof adapter.beginRegistration !== 'function') throw new Error('INVALID_TRUSTED_ADAPTER');
  server.on('upgrade',(request,tls,head) => {
    if (closed || request.url !== '/axiom' || !tls.authorized || records.size >= 16) {tls.destroy();return;}
    const cert = tls.getPeerCertificate();
    if (!cert?.raw?.length) {tls.destroy();return;}
    const peerId = createHash('sha256').update(cert.raw).digest('hex');
    wss.handleUpgrade(request,tls,head,socket => {
      const handle = Object.freeze({}), record = {handle,peerId,socket,tls,live:true,target:undefined};
      handles.set(handle,record); records.add(record);
      socket.on('error',() => {});
      socket.on('close',() => {record.live=false;records.delete(record);try {adapter.disconnect(handle);} catch {}});
      try {
        if (wireRegistration) adapter.beginRegistration(handle,{onRegistered:target => {
          record.target = target; onRegistered(Object.freeze({...target}));
        }});
        onPeer(Object.freeze({handle,peerId}));
      } catch {socket.terminate();}
    });
  });
  const update = async (change, afterFence) => {
    if (closed || busy) throw new Error('PAIRING_BUSY_OR_CLOSED');
    busy = true;
    try {
      const next = clone();
      change(next);
      if (afterFence) {grants = next; afterFence();}
      await store.save(snapshot(next));
      if (!afterFence) grants = next;
    } finally {busy = false;}
  };
  const pair = handle => {const {peerId} = get(handle); return update(next => {
    if (next.has(peerId)) throw new Error('ALREADY_PAIRED'); next.set(peerId,new Set());
  });};
  const grantBoard = (handle,board) => {const {peerId} = get(handle); if (!validBoard(board)) throw new Error('INVALID_BOARD');
    return update(next => {const boards = next.get(peerId); if (!boards) unavailable(); boards.add(boardKey(board));});};
  const revokeBoardForDevice = (peerId,board) => {if (!/^[a-f0-9]{64}$/.test(peerId) || !validBoard(board)) throw new Error('INVALID_BOARD');
    return update(next => {const boards = next.get(peerId); if (!boards) unavailable(); boards.delete(boardKey(board));},
      () => {let failure; for (const record of records) {
        if (record.peerId !== peerId || !record.target || boardKey(record.target) !== boardKey(board)) continue;
        try {adapter.revokeBoard(record.handle,record.target);} catch (error) {failure = error;}
        finally {record.live = false; record.socket.terminate();}
      } if (failure) throw failure;});};
  const revokeBoard = (handle,board) => revokeBoardForDevice(get(handle).peerId,board);
  const revokePeer = peerId => {if (!/^[a-f0-9]{64}$/.test(peerId)) unavailable();
    return update(next => {if (!next.delete(peerId)) unavailable();},() => {
      try {adapter.revokeDevice(peerId);} finally {
        for (const record of records) if (record.peerId === peerId) {record.live = false; record.socket.terminate();}
      }
    });};
  const revokeDevice = handle => revokePeer(get(handle).peerId);
  const register = (handle,registration) => {
    if (wireRegistration) throw new Error('WIRE_REGISTRATION_REQUIRED');
    if (!policy.authorize(handle,registration,'register')) unavailable();
    const record = get(handle), target = adapter.register(handle,registration);
    record.target = target;
    return target;
  };
  const listen = async port => {
    if (closed || !Number.isInteger(port) || port < 0 || port > 65535) throw new Error('INVALID_LISTEN');
    await new Promise((resolve,reject) => {server.once('error',reject);server.listen(port,'127.0.0.1',() => {server.off('error',reject);resolve();});});
    return server.address().port;
  };
  const close = async () => {
    if (closed) return;
    closed = true;
    let failure;
    try {adapter.close();} catch (error) {failure = error;}
    for (const record of records) {record.live=false;record.socket.terminate();}
    wss.close();
    if (server.listening) await new Promise(resolve => server.close(resolve));
    if (failure) throw failure;
  };
  return Object.freeze({listen,pair,grantBoard,revokeBoard,revokeBoardForDevice,revokeDevice,revokePeer,register,close});
}
