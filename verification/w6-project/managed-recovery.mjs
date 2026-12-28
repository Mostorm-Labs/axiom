import test from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {readFile,writeFile} from 'node:fs/promises';
import {captureCheckpoint,restoreCheckpoint} from '../../sdk/native/node/checkpoint.mjs';
import {skip,sample,documentId,hash,shape,setup} from './managed-fixture.mjs';

test('an existing project in a locked directory is not managed identity', {skip}, async()=>{
  const x=await setup();
  try {
    const target=path.join(x.directory,'project.axiom');await writeFile(target,x.source,{mode:0o600});
    await assert.rejects(x.owner.importManaged(),/MANAGED_ALREADY_EXISTS/);
    assert.throws(()=>x.owner.managedLease(),/MANAGED_NOT_IMPORTED/);
    assert.equal(hash(await readFile(target)),hash(x.source));
  } finally {await x.close();}
});

for(const afterPublish of [false,true]) test(`interrupted managed write ${afterPublish?'after':'before'} publication requires recovery and never replays`, {skip}, async()=>{
  let interrupted=false;
  const x=await setup(host=>({...host,async replaceManaged(bytes,expected){interrupted=true;if(afterPublish)await host.replaceManaged(bytes,expected);throw Error('TEST_INTERRUPTED');}}));
  try {
    const lease=await x.owner.importManaged(), file=path.join(x.directory,'project.axiom'),before=hash(await readFile(file));
    await shape(x.owner);await assert.rejects(x.owner.saveManaged(lease),/TEST_INTERRUPTED/);assert.equal(interrupted,true);
    assert.equal(x.owner.mode,'blocked');const after=hash(await readFile(file));assert.equal(after===before,!afterPublish);
    await x.restart();assert.equal(x.owner.mode,'blocked');
    await assert.rejects(x.owner.resume(),/OWNER_UNAVAILABLE/);
    assert.equal(hash(await readFile(file)),after);assert.equal(hash(await readFile(sample)),hash(x.source));
  } finally {await x.close();}
});

test('out-of-band changed managed file is not overwritten', {skip}, async()=>{
  const x=await setup();
  try {
    const lease=await x.owner.importManaged(), file=path.join(x.directory,'project.axiom');await shape(x.owner);
    const tampered=Buffer.from('external change');await writeFile(file,tampered);
    await assert.rejects(x.owner.saveManaged(lease),/MANAGED_SOURCE_CHANGED/);
    assert.equal(x.owner.mode,'blocked');assert.deepEqual(await readFile(file),tampered);
  } finally {await x.close();}
});

test('handoff invalidates the old lease and only the returned writer can save', {skip}, async()=>{
  const x=await setup();let browserHost,browser;
  try {
    const old=await x.owner.importManaged(),before=await x.owner.readManaged(old);
    const checkpoint=await x.owner.giveToBrowser(()=>{});
    await assert.rejects(x.owner.saveManaged(old),/OWNER_UNAVAILABLE/);
    browserHost=await createHeadlessHost({library:x.library});
    browser=await restoreCheckpoint(browserHost,checkpoint,{documentId,permission:'localSingleUser'});
    const basis=await browser.readSceneBasis();
    await browser.createShape({objectId:'cccccccccccccccccccccccccccccccd',generation:basis.generation,kind:'rectangle',bounds:{x:20,y:25,width:30,height:20}});
    await x.owner.takeFromBrowser(async revision=>{const result=await captureCheckpoint(browser,documentId,revision);await browser.close();browser=undefined;return result;});
    x.owner.authorize();await assert.rejects(x.owner.saveManaged(old),/MANAGED_LEASE_STALE/);
    const current=x.owner.managedLease(),saved=await x.owner.saveManaged(current),after=await x.owner.readManaged(saved);
    assert.notEqual(hash(after),hash(before));assert.equal((await x.owner.controller.readSceneIndex()).objects.length,3);
  } finally {if(browser)await browser.close();if(browserHost)await browserHost.close();await x.close();}
});
