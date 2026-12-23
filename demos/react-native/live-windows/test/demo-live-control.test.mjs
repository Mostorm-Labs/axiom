import test from 'node:test';
import assert from 'node:assert/strict';
import {createDemoLiveControl} from '../../src/demo-live-control.mjs';

const safe = {verifiedTls:true,protectedPrivateKey:true,durableGrants:true,perBoardEnforcement:true,noReplay:true,loopbackOnly:true};
function setup(overrides = {}) {
  const calls = [], board = Object.freeze({board:'selected'});
  const adapter = {
    checkSecurity:async () => safe,
    beginPairing:async () => ({fingerprint:'ab'.repeat(32),token:'opaque-candidate'}),
    confirmPairing:async token => {calls.push(['pair',token]);},
    grantBoard:async value => {calls.push(['grant',value]);},
    revokeBoard:async value => {calls.push(['revokeBoard',value]);},
    revokeDevice:async () => {calls.push(['revokeDevice']);},
    stop:async () => {calls.push(['stop']);},
    ...overrides,
  };
  const control = createDemoLiveControl(adapter,board);
  return {control,calls,board};
}

test('missing native safety capability refuses connection before pairing begins', async () => {
  const disabled = createDemoLiveControl(null,{});
  assert.equal(disabled.state.phase,'unavailable');
  await assert.rejects(disabled.begin(),/LIVE_UNAVAILABLE/);
  for (const key of Object.keys(safe)) {
    let opened = false;
    const {control} = setup({checkSecurity:async()=>({...safe,[key]:false}),beginPairing:async()=>{opened=true;}});
    await assert.rejects(control.begin(),/LIVE_UNAVAILABLE/);
    assert.equal(opened,false); assert.equal(control.state.phase,'error');
  }
});

test('explicit device confirmation and current-board grant are separate actions', async () => {
  const {control,calls,board} = setup();
  assert.equal(control.state.phase,'off');
  await assert.rejects(control.grant(),/LIVE_UNAVAILABLE/);
  await control.begin(); assert.equal(control.state.phase,'confirm');
  assert.equal(control.state.fingerprint,'ab'.repeat(32)); assert.deepEqual(calls,[]);
  await control.confirm(); assert.deepEqual(calls,[['pair','opaque-candidate']]);
  assert.equal(control.state.phase,'paired');
  await control.grant(); assert.deepEqual(calls.at(-1),['grant',board]);
  await control.revokeBoard(); assert.deepEqual(calls.at(-1),['revokeBoard',board]);
  assert.equal(control.state.phase,'paired');
  await control.revokeDevice(); assert.deepEqual(calls.slice(-2),[['revokeDevice'],['stop']]);
  assert.equal(control.state.phase,'off'); assert.equal(control.state.fingerprint,undefined);
});

test('stop fences late capability discovery and late pairing', async () => {
  let finish, opened = 0;
  const {control,calls} = setup({checkSecurity:()=>new Promise(resolve=>{finish=resolve;}),
    beginPairing:async()=>{opened++;return {fingerprint:'ab'.repeat(32),token:'x'};}});
  const pending = control.begin(); await control.stop(); finish(safe);
  await assert.rejects(pending,/LIVE_STOPPED/); assert.equal(opened,0); assert.equal(control.state.phase,'off');
  assert.deepEqual(calls,[['stop']]);
  let finishPair;
  const second = setup({beginPairing:()=>new Promise(resolve=>{finishPair=resolve;})});
  const pendingPair = second.control.begin(); await Promise.resolve();
  await second.control.stop(); finishPair({fingerprint:'ab'.repeat(32),token:'x'});
  await assert.rejects(pendingPair,/LIVE_STOPPED/);
  assert.equal(second.control.state.phase,'off'); assert.deepEqual(second.calls,[['stop'],['stop']]);
});

test('invalid identity and failed stop remain unavailable', async () => {
  const invalid = setup({beginPairing:async()=>({fingerprint:'unverified-name',token:'x'})});
  await assert.rejects(invalid.control.begin(),/LIVE_UNAVAILABLE/);
  assert.equal(invalid.control.state.phase,'error');
  assert.deepEqual(invalid.calls,[['stop']]);
  const failed = setup({stop:async()=>{throw Error('stop failed');}});
  await assert.rejects(failed.control.stop(),/stop failed/);
  assert.equal(failed.control.state.phase,'error');
  await assert.rejects(failed.control.begin(),/LIVE_UNAVAILABLE/);
});
