import test from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {readFile} from 'node:fs/promises';
import {openProjectBundle} from '../../sdk/native/node/project-bundle.mjs';
import {skip,sample,hash,shape,setup} from './managed-fixture.mjs';

test('explicit managed import saves, reopens and rejects stale or competing writers', {skip}, async()=>{
  let captures=0;
  const x=await setup(host=>({...host,get available(){return host.available;},async open(...args){
    const controller=await host.open(...args);
    return {...controller,captureSnapshot(metadata){captures++;return controller.captureSnapshot(metadata);}};
  }}));
  let reviewHost,review;
  try {
    assert.throws(()=>x.owner.managedLease(),/MANAGED_NOT_IMPORTED/);
    await assert.rejects(createHeadlessHost({library:x.library,directory:x.directory}),/OWNER_BUSY/);
    const first=await x.owner.importManaged(), original=hash(x.source), before=await x.owner.readManaged(first);
    assert.notEqual(hash(before),original);assert.equal(hash(await readFile(sample)),original);
    await shape(x.owner);
    const beforeSave=captures;
    const results=await Promise.allSettled([x.owner.saveManaged(first),x.owner.saveManaged(first)]);
    assert.equal(results.filter(r=>r.status==='fulfilled').length,1);
    assert.match(results.find(r=>r.status==='rejected').reason.message,/MANAGED_VERSION_CONFLICT/);
    assert.equal(captures-beforeSave,1,'the managed bundle and recovery record must share one snapshot');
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
