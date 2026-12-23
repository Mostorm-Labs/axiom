import test from 'node:test';
import assert from 'node:assert/strict';
import {createWindowsPairingStore} from '../windows-store.mjs';

test('the Windows bridge passes snapshots through and does not hide store failures', async () => {
  assert.throws(() => createWindowsPairingStore(undefined),/PAIRING_STORE_UNAVAILABLE/);
  let value = '{"version":1,"devices":[]}';
  const store = createWindowsPairingStore({load:async()=>value,save:async next=>{value=next;}});
  assert.deepEqual(await store.load(),{version:1,devices:[]});
  await store.save({version:1,devices:[{peerId:'id',boards:[]}]});
  assert.equal(JSON.parse(value).devices[0].peerId,'id');
  value = 'corrupt'; await assert.rejects(store.load(),SyntaxError);
  const failing = createWindowsPairingStore({load:async()=>value,save:async()=>{throw Error('write failed');}});
  await assert.rejects(failing.save({}),/write failed/);
});
