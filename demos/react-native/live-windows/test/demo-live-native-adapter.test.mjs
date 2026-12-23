import test from 'node:test';
import assert from 'node:assert/strict';
import {createMountedLiveAdapter} from '../../src/demo-live-native-adapter.mjs';
import {createDemoLiveControl} from '../../src/demo-live-control.mjs';

const tick=()=>new Promise(resolve=>setTimeout(resolve,0));
const client='a'.repeat(64),server='b'.repeat(64),boardA='1'.repeat(32),boardB='2'.repeat(32);
function setup() {
  let id=0, documentId=boardA, writes=0, held=false, contents=JSON.stringify({version:1,devices:[]});
  const sessions=new Map(), opens=[], responses=[];
  const deliver=(token,frame)=>{const s=sessions.get(token);if(s.wait){const resolve=s.wait;s.wait=undefined;resolve(frame);}else s.queue.push(frame);};
  const native={capabilities:async()=>JSON.stringify({verifiedTls:true,protectedPrivateKey:true,loopbackOnly:true}),
    newId:async()=>String(++id).padStart(32,'0'),open:async token=>{sessions.set(token,{queue:[]});opens.push(token);return token;},
    receive:token=>{const s=sessions.get(token);return s.queue.length?Promise.resolve(s.queue.shift()):new Promise(resolve=>{s.wait=resolve;});},
    send:async (token,raw)=>{const frame=JSON.parse(raw);
      if(frame.method==='session.register') deliver(token,'m'+JSON.stringify({jsonrpc:'2.0',id:frame.id,result:{protocol:'axiom-live-trusted/1',connectionId:'conn'}}));
      else responses.push(frame);},
    close:async token=>{if(sessions.has(token))deliver(token,'c');}};
  const store={acquire:async()=>{if(held)throw Error('busy');held=true;},release:async()=>{held=false;},
    load:async()=>{if(!held)throw Error('lock');return contents;},save:async value=>{if(!held)throw Error('lock');contents=value;}};
  const controller={readState:async()=>({documentId,surface:{available:true}}),readBuildInfo:async()=>({features:{imageExport:0}}),
    exportSceneJson:async()=>({basis:{generation:'1'},scene:{version:1,objects:[]}}),
    importSceneJson:async()=>{writes++;return {status:'applied'};},applyScenePatch:async()=>{writes++;return {status:'applied'};}};
  const make=()=>createMountedLiveAdapter({native,security:{inspectClientCertificate:async()=>true},store,controller,
    clientFingerprint:client,serverFingerprint:server,port:1234});
  return {native,store,make,controller,opens,responses,deliver,setBoard:value=>{documentId=value;},
    records:()=>JSON.parse(contents),writes:()=>writes,isHeld:()=>held};
}

test('native capability refusal occurs before store or socket access', async () => {
  const s=setup();s.native.capabilities=async()=>JSON.stringify({verifiedTls:true,protectedPrivateKey:true,loopbackOnly:false});
  const control=createDemoLiveControl(s.make(),s.controller);await assert.rejects(control.begin(),/LIVE_UNAVAILABLE/);
  assert.equal(s.opens.length,0);assert.equal(s.isHeld(),false);
});

test('failed durable pairing write closes the connection and releases the store', async () => {
  const s=setup();s.store.save=async()=>{throw Error('storage failed');};
  const control=createDemoLiveControl(s.make(),s.controller);
  await control.begin();await assert.rejects(control.confirm(),/storage failed/);
  assert.equal(control.state.phase,'error');assert.equal(s.isHeld(),false);
  assert.equal(s.records().devices.length,0);
});

test('explicit pair and board grant attach the mounted Controller, stop and revoke persist', async () => {
  const s=setup(), control=createDemoLiveControl(s.make(),s.controller);
  await control.begin();assert.equal(control.state.phase,'confirm');
  assert.equal(s.records().devices.length,0);
  await control.confirm();assert.deepEqual(s.records().devices[0].boards,[]);
  await control.grant();assert.equal(control.state.phase,'authorized');
  assert.deepEqual(s.records().devices[0].boards,[boardA]);const token=s.opens.at(-1);
  const target={sessionId:client,canvasId:boardA,connectionId:'conn'};
  s.deliver(token,'m'+JSON.stringify({jsonrpc:'2.0',id:1,method:'scene.read',params:{target}}));await tick();
  assert.equal(s.responses.at(-1).result.basis.generation,'1');
  s.setBoard(boardB);
  s.deliver(token,'m'+JSON.stringify({jsonrpc:'2.0',id:2,method:'scene.patch',params:{target,basis:{generation:'1'},changes:[]}}));await tick();
  assert.equal(s.responses.at(-1).error.message,'SDK_ERROR');assert.equal(s.writes(),0);
  await control.revokeBoard();assert.deepEqual(s.records().devices[0].boards,[]);
  await control.stop();assert.equal(s.isHeld(),false);
  const prior=s.opens.length, restarted=createDemoLiveControl(s.make(),s.controller);
  assert.equal(restarted.state.phase,'off');assert.equal(s.opens.length,prior);
  await restarted.begin();await restarted.confirm();assert.deepEqual(s.records().devices[0].boards,[]);
  await restarted.revokeDevice();assert.deepEqual(s.records().devices,[]);await restarted.stop();
});
