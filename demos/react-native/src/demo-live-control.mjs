// The Demo currently passes no adapter: a reviewed native transport is required.
// An adapter must authenticate the peer, retain private keys in protected
// platform storage, persist grants safely and fence work on stop/revocation.
const required = ['checkSecurity','beginPairing','confirmPairing','grantBoard','revokeBoard','revokeDevice','stop'];
const security = ['verifiedTls','protectedPrivateKey','durableGrants','perBoardEnforcement','noReplay','loopbackOnly'];

export function createDemoLiveControl(adapter, board, onChange = () => {}) {
  const available = !!adapter && required.every(name => typeof adapter[name] === 'function');
  let phase = available ? 'off' : 'unavailable', fingerprint, candidate, busy = false, epoch = 0;
  const snapshot = () => Object.freeze({phase,fingerprint,busy});
  const report = () => {try {onChange(snapshot());} catch {}};
  if (available && typeof adapter.subscribe === 'function') adapter.subscribe(next => {
    if (next === 'disconnected' && phase === 'authorized') {phase='disconnected';report();}
  });
  const invalid = () => {throw new Error('LIVE_UNAVAILABLE');};
  const run = async (allowed, action) => {
    if (!available || busy || !allowed.includes(phase)) invalid();
    busy = true; const revision = epoch; report();
    try {
      const guard = () => {if (revision !== epoch) throw new Error('LIVE_STOPPED');};
      const result = await action(guard);
      if (revision !== epoch) {
        try {await adapter.stop();} catch (error) {phase = 'error'; throw error;}
        throw new Error('LIVE_STOPPED');
      }
      if ('phase' in result) phase = result.phase;
      if ('candidate' in result) candidate = result.candidate;
      if ('fingerprint' in result) fingerprint = result.fingerprint;
    } catch (error) {
      if (revision === epoch) {
        phase = 'error'; fingerprint = undefined; candidate = undefined;
        try {await adapter.stop();} catch { /* Remain fail-closed and require another stop. */ }
      }
      throw error;
    } finally {busy = false; report();}
  };
  const begin = () => run(['off'], async guard => {
    const proof = await adapter.checkSecurity();
    guard();
    if (!proof || !security.every(name => proof[name] === true)) invalid();
    const next = await adapter.beginPairing();
    if (!next || typeof next.fingerprint !== 'string' || !/^[a-f0-9]{64}$/.test(next.fingerprint) || !next.token) invalid();
    return {candidate:next.token,fingerprint:next.fingerprint,phase:'confirm'};
  });
  const confirm = () => run(['confirm'], async () => {await adapter.confirmPairing(candidate);return {candidate:undefined,phase:'paired'};});
  const grant = () => run(['paired','disconnected'], async () => {await adapter.grantBoard(board);return {phase:'authorized'};});
  const revokeBoard = () => run(['authorized','disconnected'], async () => {await adapter.revokeBoard(board);return {phase:'paired'};});
  const revokeDevice = () => run(['paired','authorized','disconnected'], async () => {
    await adapter.revokeDevice(); await adapter.stop(); return {fingerprint:undefined,phase:'off'};
  });
  const stop = async () => {
    const revision = ++epoch; candidate = undefined; fingerprint = undefined;
    if (!available) {phase = 'unavailable'; report(); return;}
    phase = 'stopping'; report();
    try {await adapter.stop(); if (revision === epoch) phase = 'off';}
    catch (error) {if (revision === epoch) phase = 'error'; throw error;}
    finally {report();}
  };
  return Object.freeze({begin,confirm,grant,revokeBoard,revokeDevice,stop,get state() {return snapshot();}});
}
