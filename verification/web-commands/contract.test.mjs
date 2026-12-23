import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {createWebCommandClient} from '../../sdk/web/axiom.mjs';

const vectors=JSON.parse(await readFile(new URL('../command-contract/cases.json',import.meta.url)));
const target={sessionId:'s',canvasId:'same-name',connectionId:'one'};
const basis=vectors.liveVector.basis;
const err=(fn,code)=>assert.rejects(fn,e=>e.code===code);
test('W0 live vectors, permissions, identity, basis and no replay',async()=>{
  const api=createWebCommandClient();let allow=true, writes=0, fail=false;
  const controller={readBuildInfo:()=>({features:{scenePatchAtomic:0}}),exportSceneJson:async()=>({basis,scene:{version:1,objects:[]},generation:basis.generation}),
    applyScenePatch:async()=>{writes++;if(fail)throw Error('lost result');return vectors.liveVector.partial;}};
  const revoke=api.register({target,controller,authorize:()=>allow});
  assert.equal((await api.capabilities(target)).contractVersion,vectors.contractVersion);
  const missing=await api.capabilities(target);assert.ok(!missing.methods.includes('scene.patchAtomic'));
  await err(()=>api.execute({command:'live_patch_atomic',target,basis,changes:[]}), 'LIVE_CAPABILITY_UNSUPPORTED');
  await err(()=>api.execute({command:'live_patch',target,basis,changes:'bad'}),'INVALID_ARGUMENTS');
  await err(()=>api.execute({command:'live_patch',target,basis,changes:[]}),'LIVE_READ_REQUIRED_NOT_DISPATCHED');
  await api.execute({command:'live_read',target});
  await err(()=>api.batch({target,basis:{...basis,generation:'99'},changes:[]}),'LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
  const partial=await api.batch({target,basis,changes:[]});assert.deepEqual(partial,vectors.liveVector.partial);assert.equal(writes,1);
  await err(()=>api.batch({target,basis,changes:[]}),'LIVE_READ_REQUIRED_NOT_DISPATCHED');
  await api.execute({command:'live_read',target});fail=true;
  await err(()=>api.batch({target,basis,changes:[]}),'LIVE_WRITE_OUTCOME_UNKNOWN');assert.equal(writes,2);
  await err(()=>api.batch({target,basis,changes:[]}),'LIVE_READ_REQUIRED_NOT_DISPATCHED');assert.equal(writes,2);
  await api.execute({command:'live_read',target});allow=false;
  await err(()=>api.batch({target,basis,changes:[]}),'LIVE_ACCESS_DENIED');assert.equal(writes,2);
  allow=true;revoke();await err(()=>api.execute({command:'live_read',target}),'LIVE_TARGET_UNAVAILABLE');
  api.register({target,controller,authorize:()=>true});revoke();assert.equal((await api.execute({command:'live_read',target})).generation,basis.generation);
});

test('route supersession, in-flight fencing and captured values',async()=>{
  const api=createWebCommandClient();let release, started;
  const arrived=new Promise(r=>started=r), gate=new Promise(r=>release=r);
  let seen;
  const controller={exportSceneJson:async()=>({basis,scene:{version:1,objects:[]},generation:basis.generation}),
    applyScenePatch:async changes=>{seen=changes;started();await gate;return vectors.liveVector.partial;}};
  let allowed=true;
  const revoke=api.register({target,controller,authorize:()=>allowed});
  await api.execute({command:'live_read',target});
  const changes=[{action:'add',after:{id:'captured'}}];
  const operation=api.batch({target,basis,changes});changes[0].after.id='changed';
  await arrived;
  await err(()=>api.execute({command:'live_read',target}),'LIVE_BUSY_NOT_DISPATCHED');
  allowed=false;revoke();
  await err(()=>api.execute({command:'live_read',target}),'LIVE_TARGET_UNAVAILABLE');
  release();assert.equal((await operation).status,'failed');assert.equal(seen[0].after.id,'captured');
  allowed=true;api.register({target,controller,authorize:()=>allowed});
  const replacement={...target,connectionId:'two'};
  api.register({target:replacement,controller,authorize:()=>allowed});
  await err(()=>api.execute({command:'live_read',target}),'LIVE_TARGET_UNAVAILABLE');
  assert.equal((await api.execute({command:'live_read',target:replacement})).generation,basis.generation);
});
