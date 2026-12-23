import test from 'node:test';
import assert from 'node:assert/strict';
import {createNativeSocketFactory} from '../../src/demo-live-native-socket.mjs';

const options = {clientFingerprint:'a'.repeat(64),serverFingerprint:'b'.repeat(64),port:1234};
const tick = () => new Promise(resolve=>setTimeout(resolve,0));
function fakeNative() {
  let counter = 0;const calls=[], pending=new Map();
  const native = {
    newId:async()=>String(++counter).padStart(32,'0'),
    open:async token=>{calls.push(['open',token]);return token;},
    receive:token=>new Promise(resolve=>pending.set(token,resolve)),
    send:async (token,value)=>{calls.push(['send',token,value]);},
    close:async token=>{calls.push(['close',token]);pending.get(token)?.('c');pending.delete(token);},
  };
  return {native,calls,deliver:(token,value)=>{const resolve=pending.get(token);pending.delete(token);resolve(value);}};
}
test('native socket sends, receives and closes the current token', async () => {
  const {native,calls,deliver} = fakeNative(), factory=createNativeSocketFactory(native,options);
  const socket=await factory.open(), token=calls[0][1], messages=[];let closed=0;
  socket.onmessage=event=>messages.push(event.data);socket.onclose=()=>closed++;
  socket.send('request');await tick();deliver(token,'mreply');await tick();
  assert.deepEqual(messages,['reply']);assert.deepEqual(calls[1],['send',token,'request']);
  factory.cancel();await tick();assert.equal(socket.readyState,3);assert.equal(closed,1);
  assert.equal(calls.filter(call=>call[0]==='close').length,1);
});
test('cancel during native open closes the token and rejects late completion', async () => {
  const {native,calls}=fakeNative();let finish;
  native.open=token=>{calls.push(['open',token]);return new Promise(resolve=>{finish=()=>resolve(token);});};
  const factory=createNativeSocketFactory(native,options), opening=factory.open();await tick();
  await assert.rejects(factory.open(),/LIVE_BUSY/);factory.cancel();finish();
  await assert.rejects(opening,/LIVE_STOPPED/);
  assert.ok(calls.some(call=>call[0]==='close'));
});
test('malformed or disconnected native frames cannot reach the Agent', async () => {
  const {native,calls,deliver}=fakeNative(), factory=createNativeSocketFactory(native,options);
  const first=await factory.open(), token=calls[0][1];let messages=0;first.onmessage=()=>messages++;
  await tick();deliver(token,'invalid');await tick();assert.equal(first.readyState,3);assert.equal(messages,0);
  const second=await factory.open();assert.equal(second.readyState,1);factory.cancel();
});
test('two unanswered idle intervals close the transport', async () => {
  const {native,calls,deliver}=fakeNative(), factory=createNativeSocketFactory(native,options);
  const socket=await factory.open(), token=calls[0][1];socket.onmessage=()=>{};
  await tick();deliver(token,'i');await tick();assert.equal(socket.readyState,1);
  deliver(token,'i');await tick();assert.equal(socket.readyState,3);
});
test('failed native close remains an error until a later close succeeds', async () => {
  const {native}=fakeNative();let attempts=0;
  native.close=async()=>{if(++attempts===1)throw Error('close failed');};
  const factory=createNativeSocketFactory(native,options),socket=await factory.open();
  socket.close();await assert.rejects(factory.shutdown(),/close failed/);
  await factory.shutdown();assert.equal(attempts,2);
});
