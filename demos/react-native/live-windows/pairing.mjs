// In-memory policy only. authenticate must be supplied by a trusted transport
// after cryptographically verifying the peer; it is not implemented here.
export function createPairingPolicy({authenticate}) {
  if (typeof authenticate !== 'function') throw new Error('INVALID_AUTHENTICATOR');
  const devices = new Map(), candidates = new WeakMap(), handles = new WeakMap(), leases = new WeakMap();
  let closed = false, epoch = 0;
  const unavailable = () => { throw new Error('PEER_UNAVAILABLE'); };
  const live = peer => { try { return peer.active() === true; } catch { return false; } };
  const validDevice = handle => {
    const device = handles.get(handle);
    if (closed || !device || devices.get(device.identity) !== device) unavailable();
    return device;
  };
  const validLease = lease => {
    const item = leases.get(lease);
    if (!item || closed || devices.get(item.device.identity) !== item.device ||
        item.device.current !== item || !live(item.peer)) unavailable();
    return item;
  };
  const validBoard = board => {
    if (typeof board !== 'string' || !board || board.length > 256) throw new Error('INVALID_BOARD');
  };
  const takeCandidate = candidate => {
    const peer = candidates.get(candidate);
    if (!peer || closed || !live(peer)) unavailable();
    candidates.delete(candidate);
    return peer;
  };
  const observe = async connection => {
    if (closed) unavailable();
    const expected = epoch;
    const proof = await authenticate(connection);
    if (closed || epoch !== expected || !proof || typeof proof.identity !== 'string' ||
        !proof.identity || proof.identity.length > 512 || typeof proof.active !== 'function') unavailable();
    const peer = {identity:proof.identity, active:proof.active};
    if (!live(peer)) unavailable();
    const candidate = Object.freeze({identity:peer.identity});
    candidates.set(candidate, peer);
    return candidate;
  };
  const bind = (device, peer) => {
    // Replacing a connection invalidates every old lease immediately.
    const item = {device,peer}, lease = Object.freeze({});
    device.current = item;
    leases.set(lease,item);
    return lease;
  };
  const pair = candidate => {
    const peer = takeCandidate(candidate);
    if (devices.has(peer.identity)) throw new Error('ALREADY_PAIRED');
    const device = {identity:peer.identity, grants:new Set(), current:undefined};
    const handle = Object.freeze({});
    devices.set(peer.identity,device); handles.set(handle,device);
    return Object.freeze({device:handle, connection:bind(device,peer)});
  };
  const reconnect = candidate => {
    const peer = takeCandidate(candidate), device = devices.get(peer.identity);
    if (!device) unavailable();
    return bind(device,peer);
  };
  const grantBoard = (handle, board) => { validBoard(board); validDevice(handle).grants.add(board); };
  const revokeBoard = (handle, board) => { validBoard(board); validDevice(handle).grants.delete(board); };
  const revokeDevice = handle => {
    const device = validDevice(handle);
    devices.delete(device.identity); device.grants.clear(); device.current = undefined;
  };
  const disconnect = lease => {
    const item = leases.get(lease);
    if (item && item.device.current === item) item.device.current = undefined;
  };
  const authorize = (lease, board) => {
    validBoard(board);
    if (!validLease(lease).device.grants.has(board)) unavailable();
  };
  const close = () => { closed = true; epoch++; devices.clear(); };
  return Object.freeze({observe,pair,reconnect,grantBoard,revokeBoard,revokeDevice,disconnect,authorize,close});
}
