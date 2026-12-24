import test from 'node:test';
import assert from 'node:assert/strict';
import {readFile,writeFile,mkdtemp,realpath,rm} from 'node:fs/promises';
import {createHash} from 'node:crypto';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {openProjectBundle} from '../../sdk/native/node/project-bundle.mjs';
import {captureCheckpoint,restoreCheckpoint} from '../../sdk/native/node/checkpoint.mjs';
import {createExclusiveOwner} from '../../packages/axiom-mcp/headless/owner.mjs';

const sdk=process.env.AXIOM_W6_NATIVE_SDK, sample=process.env.AXIOM_W6_PROJECT_SAMPLE;
const skip=(!sdk || !sample) && 'set AXIOM_W6_NATIVE_SDK and AXIOM_W6_PROJECT_SAMPLE';
const documentId='481914a27d4e4ea882028dd146bd0123', fontId='0202fc00000000000000000000000000';
const hash=data=>createHash('sha256').update(data).digest('hex');
const font=async entry=>entry.resourceId===fontId ? new Uint8Array(await readFile(new URL('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url))) : undefined;
const shape=async owner=>{const basis=await owner.controller.readSceneBasis();return owner.controller.createShape({objectId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab',generation:basis.generation,kind:'rectangle',bounds:{x:40,y:40,width:40,height:30}});};
async function setup(wrap=host=>host) {
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-managed-')));
  const library=path.join(sdk,'lib/axiom.framework/axiom'), source=new Uint8Array(await readFile(sample));
  let host=await createHeadlessHost({library,directory});
  let owner=await createExclusiveOwner({host:wrap(host),documentId});
  await owner.openProject(source,font);owner.authorize();
  return {directory,library,source,get host(){return host;},get owner(){return owner;},async restart(){await owner.close();host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});},async close(){await owner.close();await rm(directory,{recursive:true,force:true});}};
}

test('explicit managed import saves, reopens and rejects stale or competing writers', {skip}, async()=>{
  const x=await setup();let reviewHost,review;
  try {
    assert.throws(()=>x.owner.managedLease(),/MANAGED_NOT_IMPORTED/);
    await assert.rejects(createHeadlessHost({library:x.library,directory:x.directory}),/OWNER_BUSY/);
    const first=await x.owner.importManaged(), original=hash(x.source), before=await x.owner.readManaged(first);
    assert.notEqual(hash(before),original);assert.equal(hash(await readFile(sample)),original);
    await shape(x.owner);
    const results=await Promise.allSettled([x.owner.saveManaged(first),x.owner.saveManaged(first)]);
    assert.equal(results.filter(r=>r.status==='fulfilled').length,1);
    assert.match(results.find(r=>r.status==='rejected').reason.message,/MANAGED_VERSION_CONFLICT/);
    const saved=results.find(r=>r.status==='fulfilled').value;
    assert.notEqual(saved.sha256,first.sha256);
    await assert.rejects(x.owner.saveManaged({...saved,documentId:'11111111111111111111111111111111'}),/MANAGED_LEASE_STALE/);
    await assert.rejects(x.owner.saveManaged({...saved,version:first.version}),/MANAGED_VERSION_CONFLICT/);
    const bytes=await x.owner.readManaged(saved), resources=(await x.owner.controller.resources.list()).entries.map(({resourceId,kind,sha256})=>({resourceId,kind,sha256}));
    const image=hash((await x.owner.controller.exportImage({format:'png'})).bytes);
    await x.restart();await x.owner.resume();x.owner.authorize();
    await assert.rejects(x.owner.saveManaged(saved),/MANAGED_LEASE_STALE/);
    const renewed=x.owner.managedLease();assert.notEqual(renewed.lease,saved.lease);
    assert.deepEqual(await x.owner.readManaged(renewed),bytes);
    reviewHost=await createHeadlessHost({library:x.library});review=(await openProjectBundle(reviewHost,bytes)).controller;
    assert.equal((await review.readState()).objects,3);
    assert.deepEqual((await review.resources.list()).entries.map(({resourceId,kind,sha256})=>({resourceId,kind,sha256})),resources);
    assert.equal(hash((await review.exportImage({format:'png'})).bytes),image);
    x.owner.revoke();await assert.rejects(x.owner.saveManaged(renewed),/OWNER_UNAVAILABLE/);
    assert.equal(hash(await readFile(path.join(x.directory,'project.axiom'))),hash(bytes));
    assert.equal(hash(await readFile(sample)),original);
  } finally {if(review)await review.close();if(reviewHost)await reviewHost.close();await x.close();}
});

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
