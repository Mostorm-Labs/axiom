import test from 'node:test';
import assert from 'node:assert/strict';
import {createPairingPolicy} from '../pairing.mjs';

const fakeTransport = identity => ({identity, open:true});
const policy = () => createPairingPolicy({authenticate:async connection => {
  if (!connection.verified) throw new Error('TRANSPORT_AUTH_FAILED');
  return {identity:connection.identity,active:() => connection.open};
}});
const verified = identity => Object.assign(fakeTransport(identity),{verified:true});

test('pairing and every board grant are explicit and device-bound', async () => {
  const p = policy(), a = verified('device-a'), b = verified('device-b');
  await assert.rejects(p.observe(fakeTransport('device-a')),/TRANSPORT_AUTH_FAILED/);
  const candidate = await p.observe(a);
  assert.throws(() => p.reconnect(candidate),/PEER_UNAVAILABLE/);
  const paired = p.pair(await p.observe(a));
  assert.throws(() => p.authorize(paired.connection,'board-a'),/PEER_UNAVAILABLE/);
  p.grantBoard(paired.device,'board-a'); p.authorize(paired.connection,'board-a');
  assert.throws(() => p.authorize(paired.connection,'board-b'),/PEER_UNAVAILABLE/);
  assert.throws(() => p.reconnect(candidate),/PEER_UNAVAILABLE/);
  const other = p.pair(await p.observe(b));
  assert.throws(() => p.authorize(other.connection,'board-a'),/PEER_UNAVAILABLE/);
  p.grantBoard(other.device,'board-b'); p.authorize(other.connection,'board-b');
  p.revokeBoard(paired.device,'board-a');
  assert.throws(() => p.authorize(paired.connection,'board-a'),/PEER_UNAVAILABLE/);
  p.authorize(other.connection,'board-b'); p.close();
});

test('reconnect authenticates the same identity and invalidates old leases', async () => {
  const p = policy(), first = verified('device-a');
  const paired = p.pair(await p.observe(first)); p.grantBoard(paired.device,'board-a');
  const wrong = await p.observe(verified('device-b'));
  assert.throws(() => p.reconnect(wrong),/PEER_UNAVAILABLE/);
  first.open = false;
  assert.throws(() => p.authorize(paired.connection,'board-a'),/PEER_UNAVAILABLE/);
  const second = verified('device-a'), resumed = p.reconnect(await p.observe(second));
  p.authorize(resumed,'board-a');
  assert.throws(() => p.authorize(paired.connection,'board-a'),/PEER_UNAVAILABLE/);
  p.disconnect(paired.connection); p.authorize(resumed,'board-a');
  const afterRevocation = await p.observe(verified('device-a'));
  p.revokeDevice(paired.device);
  assert.throws(() => p.authorize(resumed,'board-a'),/PEER_UNAVAILABLE/);
  assert.throws(() => p.grantBoard(paired.device,'board-a'),/PEER_UNAVAILABLE/);
  assert.throws(() => p.reconnect(afterRevocation),/PEER_UNAVAILABLE/);
  p.close();
});

test('disconnect, forged handles, inactive peers and late authentication fail closed', async () => {
  let complete;
  const p = createPairingPolicy({authenticate:() => new Promise(resolve => {complete=resolve;})});
  const pending = p.observe({}); p.close();
  complete({identity:'late',active:() => true}); await assert.rejects(pending,/PEER_UNAVAILABLE/);
  const p2 = policy(), connection = verified('device-a');
  const candidate = await p2.observe(connection); connection.open = false;
  assert.throws(() => p2.pair(candidate),/PEER_UNAVAILABLE/);
  connection.open = true;
  const paired = p2.pair(await p2.observe(connection)); p2.grantBoard(paired.device,'board-a');
  assert.throws(() => p2.authorize({},'board-a'),/PEER_UNAVAILABLE/);
  assert.throws(() => p2.grantBoard({},'board-a'),/PEER_UNAVAILABLE/);
  p2.disconnect(paired.connection);
  assert.throws(() => p2.authorize(paired.connection,'board-a'),/PEER_UNAVAILABLE/);
  p2.close();
});
