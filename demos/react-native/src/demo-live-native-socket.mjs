// Native open returns only after platform TLS validation and peer pinning. The
// native module also bounds receive queues and fences callbacks by opaque token.
export function createNativeSocketFactory(native, {clientFingerprint,serverFingerprint,port}) {
  if (!native || ['newId','open','receive','send','close'].some(name=>typeof native[name] !== 'function') ||
      !/^[a-f0-9]{64}$/.test(clientFingerprint) || !/^[a-f0-9]{64}$/.test(serverFingerprint) ||
      !Number.isInteger(port) || port < 1 || port > 65535) throw new Error('LIVE_NATIVE_UNAVAILABLE');
  return createSocketFactory(native, id => native.open(id,clientFingerprint,serverFingerprint,port), 2);
}

export function createLoopbackSocketFactory(native) {
  return createSocketFactory(native, id => native.openLocal(id), Infinity);
}

function createSocketFactory(native, connect, idleLimit) {
  let generation = 0, token, activeSocket, opening = false, closing = Promise.resolve(), failedClose;
  const closeNative = value => {if (value) {
    failedClose=undefined;
    closing=Promise.resolve().then(()=>native.close(value)).catch(error=>{failedClose=value;throw error;});
    void closing.catch(()=>{});
  }};
  const cancel = () => {generation++;const old=token;token=undefined;if (activeSocket) activeSocket.close();else closeNative(old);};
  const shutdown = async () => {cancel();if (failedClose) closeNative(failedClose);await closing;};
  const open = async () => {
    if (token || opening) throw new Error('LIVE_BUSY');
    opening = true;
    try {
    const revision = ++generation, id = await native.newId();
    if (revision !== generation) throw new Error('LIVE_STOPPED');
    if (typeof id !== 'string' || !/^[a-f0-9]{32}$/.test(id)) throw new Error('LIVE_INVALID_ID');
    token = id;
    try {
      const connected = await connect(id);
      if (connected !== id || revision !== generation || token !== id) throw new Error('LIVE_STOPPED');
    } catch (error) {if (token === id) token=undefined;closeNative(id);throw error;}
    let open = true, idle = 0;
    const socket = {readyState:1,onopen:null,onclose:null,onerror:null,onmessage:null,
      send(value) {
        if (!open || typeof value !== 'string') throw new Error('LIVE_UNAVAILABLE');
        idle = 0;
        void native.send(id,value).catch(()=>socket.close());
      },
      close() {
        if (!open) return;open=false;socket.readyState=3;
        if (token === id) token=undefined;if (activeSocket === socket) activeSocket=undefined;
        closeNative(id);socket.onclose?.();
      }};
    activeSocket=socket;
    const receive = async () => {
      while (open && token === id && revision === generation) {
        let frame;
        try {frame=await native.receive(id);} catch {socket.close();return;}
        if (!open || token !== id || revision !== generation) return;
        if (typeof frame !== 'string' || frame.length === 0) {socket.close();return;}
        if (frame === 'i') {if (++idle >= idleLimit) socket.close();continue;}
        if (frame === 'c') {socket.close();return;}
        if (frame[0] !== 'm' || typeof socket.onmessage !== 'function') {socket.close();return;}
        idle = 0; socket.onmessage({data:frame.slice(1)});
      }
    };
    setTimeout(()=>{if (open) void receive();},0);
    return socket;
    } finally {opening=false;}
  };
  return Object.freeze({open,cancel,shutdown});
}
