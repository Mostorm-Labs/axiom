import {createNativeSocketFactory} from './demo-live-native-socket.mjs';
import {createTrustedDemoAgent} from './demo-live-trusted.mjs';

const fingerprint = value => typeof value === 'string' && /^[a-f0-9]{64}$/.test(value);
const boardId = value => typeof value === 'string' && /^[a-f0-9]{32}$/.test(value) && !/^0+$/.test(value);
const deny = () => {throw new Error('LIVE_UNAVAILABLE');};
function validate(input) {
  if (!input || input.version !== 1 || !Array.isArray(input.devices) || input.devices.length > 64) deny();
  const peers = new Set();
  for (const item of input.devices) {
    if (!fingerprint(item?.peerId) || !fingerprint(item?.clientId) || peers.has(item.peerId) ||
        !Array.isArray(item.boards) || item.boards.length > 64 || !item.boards.every(boardId) ||
        new Set(item.boards).size !== item.boards.length) deny();
    peers.add(item.peerId);
  }
  return input;
}

// The native transport is trusted host code; it must verify the OS TLS chain,
// pin the server certificate and select a non-exportable client key. The
// current Windows implementation reports loopbackOnly=false until qualified.
export function createMountedLiveAdapter({native,security,store,controller,clientFingerprint,serverFingerprint,port}) {
  if (!native || !security || !store || !controller || !fingerprint(clientFingerprint) || !fingerprint(serverFingerprint) ||
      !Number.isInteger(port) || port < 1 || port > 65535 ||
      ['newId','capabilities','open','receive','send','close'].some(name=>typeof native[name] !== 'function') ||
      typeof security.inspectClientCertificate !== 'function' ||
      ['acquire','release','load','save'].some(name=>typeof store[name] !== 'function')) deny();
  let records, held = false, factory, agent, candidate, authorizedBoard, epoch = 0, listener = () => {};
  const guard = revision => {if (revision !== epoch) throw new Error('LIVE_STOPPED');};
  const closeTransport = () => {
    agent?.stop();agent=undefined;const previous=factory;
    return previous ? previous.shutdown().then(()=>{if (factory === previous) factory=undefined;}) : Promise.resolve();
  };
  const release = async () => {if (held) {held=false;await store.release();}};
  const save = async value => {await store.save(JSON.stringify(value));records=value;};
  const verify = async () => {
    const revision = epoch;
    const capabilities = JSON.parse(await native.capabilities());guard(revision);
    if (capabilities?.verifiedTls !== true || capabilities?.protectedPrivateKey !== true ||
        capabilities?.loopbackOnly !== true || typeof TextEncoder !== 'function' || typeof btoa !== 'function') deny();
    if (await security.inspectClientCertificate(clientFingerprint) !== true) deny();guard(revision);
    await store.acquire();held=true;
    try {guard(revision);records=validate(JSON.parse(await store.load()));guard(revision);}
    catch (error) {await release();throw error;}
    return {verifiedTls:true,protectedPrivateKey:true,durableGrants:true,perBoardEnforcement:true,noReplay:true,loopbackOnly:true};
  };
  const beginPairing = async () => {
    if (!held || !records) deny();const revision=epoch;
    factory=createNativeSocketFactory(native,{clientFingerprint,serverFingerprint,port});
    const socket=await factory.open();guard(revision);socket.close();await factory.shutdown();factory=undefined;guard(revision);
    candidate=await native.newId();guard(revision);
    if (typeof candidate !== 'string' || !/^[a-f0-9]{32}$/.test(candidate)) deny();
    return {fingerprint:serverFingerprint,token:candidate};
  };
  const confirmPairing = async token => {
    if (!held || !candidate || token !== candidate) deny();candidate=undefined;const revision=epoch;
    const next=JSON.parse(JSON.stringify(records)), existing=next.devices.find(item=>item.peerId===serverFingerprint);
    if (existing && existing.clientId !== clientFingerprint) deny();
    if (!existing) next.devices.push({peerId:serverFingerprint,clientId:clientFingerprint,boards:[]});
    guard(revision);await save(validate(next));guard(revision);
  };
  const currentBoard = async board => {
    if (board !== controller) deny();
    const state=await controller.readState();
    if (!state?.surface?.available || !boardId(state.documentId)) deny();return state.documentId;
  };
  const grantBoard = async board => {
    if (!held || !records) deny();const revision=epoch, documentId=await currentBoard(board);guard(revision);
    const next=JSON.parse(JSON.stringify(records)), device=next.devices.find(item=>item.peerId===serverFingerprint && item.clientId===clientFingerprint);
    if (!device) deny();if (!device.boards.includes(documentId)) device.boards.push(documentId);
    await save(validate(next));guard(revision);
    const ids=[await native.newId(),await native.newId()];guard(revision);
    await closeTransport();guard(revision);
    const wrapped=Object.create(controller);
    for (const method of ['exportSceneJson','importSceneJson','applyScenePatch','applyScenePatchAtomic','exportImage']) {
      if (typeof controller[method] !== 'function') continue;
      Object.defineProperty(wrapped,method,{value:async (...args)=>{await currentBoard(board).then(id=>{if(id!==documentId) deny();});return controller[method](...args);}});
    }
    factory=createNativeSocketFactory(native,{clientFingerprint,serverFingerprint,port});
    let resolveReady,rejectReady;
    const ready=new Promise((resolve,reject)=>{resolveReady=resolve;rejectReady=reject;});
    void ready.catch(()=>{});
    agent=createTrustedDemoAgent({controller:wrapped,sessionId:clientFingerprint,canvasId:documentId,
      newId:()=>ids.shift(),openVerifiedSocket:factory.open,onState:state=>{
        if (state==='connected') resolveReady();
        if (state==='disconnected' || state==='stopped') {rejectReady(new Error('LIVE_DISCONNECTED'));listener(state);}
      }});
    try {await agent.start();guard(revision);await ready;guard(revision);
      if (agent.state !== 'connected' || !agent.target) deny();authorizedBoard=documentId;}
    catch (error) {await closeTransport();throw error;}
  };
  const revokeBoard = async board => {
    if (!held || !records || board !== controller || !authorizedBoard) deny();
    const documentId=authorizedBoard, revision=++epoch;const closing=closeTransport();authorizedBoard=undefined;
    await closing;guard(revision);
    const next=JSON.parse(JSON.stringify(records)),device=next.devices.find(item=>item.peerId===serverFingerprint && item.clientId===clientFingerprint);
    if (!device) deny();device.boards=device.boards.filter(id=>id!==documentId);await save(validate(next));guard(revision);
  };
  const revokeDevice = async () => {
    if (!held || !records) deny();const revision=++epoch;const closing=closeTransport();authorizedBoard=undefined;
    await closing;guard(revision);
    const next=JSON.parse(JSON.stringify(records));next.devices=next.devices.filter(item=>item.peerId!==serverFingerprint);
    await save(validate(next));guard(revision);
  };
  const stop = async () => {++epoch;candidate=undefined;authorizedBoard=undefined;const closing=closeTransport();records=undefined;await closing;await release();};
  return Object.freeze({checkSecurity:verify,beginPairing,confirmPairing,grantBoard,revokeBoard,revokeDevice,stop,
    subscribe(fn) {listener=typeof fn==='function' ? fn : () => {};return () => {listener=()=>{};};}});
}
