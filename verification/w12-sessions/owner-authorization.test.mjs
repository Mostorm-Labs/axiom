import test from 'node:test';
import assert from 'node:assert/strict';
import {access,mkdtemp,readFile,realpath,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {restoreCheckpoint} from '../../sdk/native/node/checkpoint.mjs';
import {createExclusiveOwner} from '../../packages/axiom-mcp/headless/owner.mjs';

const sdk=process.env.AXIOM_W6_NATIVE_SDK, sample=process.env.AXIOM_W6_PROJECT_SAMPLE;
const skip=(!sdk || !sample) && 'set AXIOM_W6_NATIVE_SDK and AXIOM_W6_PROJECT_SAMPLE';
const documentId='481914a27d4e4ea882028dd146bd0123';
const fontId='0202fc00000000000000000000000000';
const font=async entry=>entry.resourceId===fontId ? new Uint8Array(await readFile(new URL('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url))) : undefined;
const gate=()=>{let release,entered;const wait=new Promise(r=>release=r),ready=new Promise(r=>entered=r);return {ready,release,async pause(){entered();await wait;}};};

async function setup(hook) {
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w12-owner-')));
  const host=await createHeadlessHost({library:path.join(sdk,'lib/axiom.framework/axiom'),directory});
  const wrapped={...host,get available(){return host.available;},
    async open(...args){const controller=await host.open(...args);return hook.controller ? hook.controller(controller) : controller;},
    async writeStore(record){if(hook.store)await hook.store(record);return host.writeStore(record);}};
  const owner=await createExclusiveOwner({host:wrapped,documentId});
  await owner.openProject(new Uint8Array(await readFile(sample)),font);owner.authorize();
  return {owner,host,directory,library:path.join(sdk,'lib/axiom.framework/axiom'),async close(){await owner.close();await rm(directory,{recursive:true,force:true});}};
}

const create=async owner=>{
  const basis=await owner.controller.readSceneBasis();
  return owner.controller.createShape({objectId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab',generation:basis.generation,kind:'rectangle',bounds:{x:40,y:40,width:40,height:30}});
};

test('revocation during pending marker prevents dispatch even after a new grant', {skip}, async()=>{
  const barrier=gate();let armed=false;
  const x=await setup({async store(record){if(armed && record.status==='pending'){armed=false;await barrier.pause();}}});
  try {
    const before=await x.owner.controller.readSceneIndex();armed=true;
    const write=create(x.owner);await barrier.ready;
    x.owner.revoke();x.owner.authorize();barrier.release();
    await assert.rejects(write,/OWNER_UNAVAILABLE/);
    assert.deepEqual(await x.owner.controller.readSceneIndex(),before);
    assert.equal((await x.owner.controller.resources.list()).entries.length,3);
    await create(x.owner);
    assert.equal((await x.owner.controller.readSceneIndex()).objects.length,before.objects.length+1);
  } finally {barrier.release();await x.close();}
});

test('queued work from a revoked grant is not admitted by a later grant', {skip}, async()=>{
  const barrier=gate();let armed=false;
  const x=await setup({controller:c=>({...c,async readSceneIndex(){if(armed){armed=false;await barrier.pause();}return c.readSceneIndex();}})});
  try {
    const basis=await x.owner.controller.readSceneBasis();armed=true;
    const read=x.owner.controller.readSceneIndex();await barrier.ready;
    const write=x.owner.controller.createShape({objectId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab',generation:basis.generation,kind:'rectangle',bounds:{x:40,y:40,width:40,height:30}});
    const imported=x.owner.importManaged(), exported=x.owner.exportProject();
    x.owner.revoke();x.owner.authorize();barrier.release();
    await Promise.all([assert.rejects(read,/OWNER_UNAVAILABLE/),assert.rejects(write,/OWNER_UNAVAILABLE/),
      assert.rejects(imported,/OWNER_UNAVAILABLE/),assert.rejects(exported,/OWNER_UNAVAILABLE/)]);
    assert.equal((await x.owner.controller.readSceneIndex()).objects.length,2);
    await assert.rejects(access(path.join(x.directory,'project.axiom')),{code:'ENOENT'});
  } finally {barrier.release();await x.close();}
});

test('revocation after dispatch fences the owner and retains the completed checkpoint', {skip}, async()=>{
  const barrier=gate();let armed=false;
  const x=await setup({controller:c=>({...c,async createShape(input){const result=await c.createShape(input);if(armed){armed=false;await barrier.pause();}return result;}})});
  let restored,reviewHost,review;
  try {
    armed=true;const write=create(x.owner);await barrier.ready;
    x.owner.revoke();barrier.release();
    await assert.rejects(write,/WRITE_OUTCOME_UNKNOWN/);
    assert.equal(x.owner.mode,'blocked');
    await assert.rejects(x.owner.controller.readSceneIndex(),/OWNER_UNAVAILABLE/);
    await x.owner.close();
    const host=await createHeadlessHost({library:x.library,directory:x.directory});
    const record=await host.readStore();assert.equal(record.status,'pending');
    restored=await createExclusiveOwner({host,documentId});assert.equal(restored.mode,'blocked');
    await assert.rejects(restored.resume(),/OWNER_UNAVAILABLE/);
    reviewHost=await createHeadlessHost({library:x.library});
    review=await restoreCheckpoint(reviewHost,record.checkpoint,{documentId,permission:'contextUnavailable'});
    assert.equal((await review.readSceneIndex()).objects.length,3);
    assert.equal((await review.resources.list()).entries.length,3);
  } finally {barrier.release();if(review)await review.close();if(reviewHost)await reviewHost.close();if(restored)await restored.close();await x.close();}
});

test('revocation during clean checkpoint publication restores the pending fence', {skip}, async()=>{
  const barrier=gate();let armed=false;
  const x=await setup({async store(record){if(armed && record.status==='clean'){armed=false;await barrier.pause();}}});
  try {
    armed=true;const write=create(x.owner);await barrier.ready;
    x.owner.revoke();barrier.release();await assert.rejects(write,/WRITE_OUTCOME_UNKNOWN/);
    assert.equal(x.owner.mode,'blocked');
    assert.equal((await x.host.readStore()).status,'pending');
  } finally {barrier.release();await x.close();}
});
