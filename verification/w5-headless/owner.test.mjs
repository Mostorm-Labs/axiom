import {test} from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {tmpdir} from 'node:os';
import {mkdtemp as posixTemp, realpath, rm} from 'node:fs/promises';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {pathToFileURL} from 'node:url';

const sdk=process.env.AXIOM_W5_NATIVE_SDK;
const windows=process.platform==='win32';
const install=process.env.AXIOM_W5_INSTALLED_ROOT;
if(windows && sdk && !install)throw Error('set AXIOM_W5_INSTALLED_ROOT to the verified local package');
const base=install?pathToFileURL(path.resolve(install)+path.sep):new URL('../../',import.meta.url);
const {createHeadlessController,createHeadlessHost}=await import(new URL('sdk/native/node/controller.mjs',base));
const {captureCheckpoint,restoreCheckpoint}=await import(new URL('sdk/native/node/checkpoint.mjs',base));
const {createExclusiveOwner}=await import(new URL('packages/axiom-mcp/headless/owner.mjs',base));
const {openProjectBundle}=await import(new URL('sdk/native/node/project-bundle.mjs',base));
const library=sdk && path.join(sdk,windows?'bin/axiom.dll':'lib/axiom.framework/axiom');
// Node mkdir mode does not create a private Windows DACL. Use the same
// private directory contract as the installed Windows host.
const mkdtemp=windows?async prefix=>execFileSync('python3.exe',['-I','-B','-S','-X','utf8','-c',
  'import sys,tempfile;print(tempfile.mkdtemp(prefix=sys.argv[1],dir=sys.argv[2]))',
  path.basename(prefix),path.dirname(prefix)],{encoding:'utf8'}).trim():posixTemp;
const documentId='1234567890abcdef1234567890abcdef';
const options={documentId,permission:'localSingleUser'};
const shape={id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,
  style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};

test('new project uses the exclusive Runtime and reopens after checkpoint and export', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-create-')));
  let host,owner,reviewHost,review;
  try {
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});
    if(windows)await assert.rejects(createHeadlessHost({library,directory}),/OWNER_BUSY/);
    await owner.createProject();
    await assert.rejects(owner.createProject(),/OWNER_UNAVAILABLE/);
    await assert.rejects(owner.exportProject(),/OWNER_UNAVAILABLE/);
    owner.authorize();
    const basis=await owner.controller.readSceneBasis();
    const created=await owner.controller.createShape({objectId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab',generation:basis.generation,kind:'rectangle',bounds:{x:40,y:40,width:30,height:20}});
    assert.equal(created.objectId,'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab');
    const bytes=await owner.exportProject();
    assert.equal(Buffer.from(bytes.subarray(0,4)).toString(),'AXMB');
    await owner.close();owner=undefined;host=undefined;
    reviewHost=await createHeadlessHost({library});review=(await openProjectBundle(reviewHost,bytes)).controller;
    assert.equal((await review.readState()).objects,1);
    assert.equal((await review.readShape(created.objectId)).id,created.objectId);
  } finally {
    if(review)await review.close();if(reviewHost)await reviewHost.close();
    if(owner)await owner.close();else if(host)await host.close();
    await rm(directory,{recursive:true,force:true});
  }
});

test('unknown initial checkpoint is fenced and inspected without replay', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-create-unknown-')));
  let host,owner,writes=0;
  try {
    host=await createHeadlessHost({library,directory});
    const injected={...host,async writeStore(value){writes++;await host.writeStore(value);throw Error('TEST_LOST_RESPONSE');}};
    owner=await createExclusiveOwner({host:injected,documentId});
    await assert.rejects(owner.createProject(),/TEST_LOST_RESPONSE/);
    assert.equal(owner.mode,'blocked');assert.equal(writes,1);
    await assert.rejects(owner.createProject(),/OWNER_UNAVAILABLE/);
    await owner.close();owner=undefined;host=undefined;
    host=await createHeadlessHost({library,directory});
    owner=await createExclusiveOwner({host,documentId});
    assert.equal(owner.mode,'stored');assert.equal(writes,1);
    await owner.resume();owner.authorize();
    assert.equal((await owner.controller.queryObjects({})).objects.length,0);
  } finally {
    if(owner)await owner.close();else if(host)await host.close();
    await rm(directory,{recursive:true,force:true});
  }
});

test('a lost managed replacement receipt leaves one published AXMB and a persistent fence', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-replace-')));
  let host,owner,attempts=0,published,receipt;
  try {
    host=await createHeadlessHost({library,directory});
    const injected={...host,async replaceManaged(bytes,expected) {
      attempts++;
      published=Uint8Array.from(bytes);
      receipt=await host.replaceManaged(bytes,expected);
      throw Error('TEST_LOST_RESPONSE');
    }};
    owner=await createExclusiveOwner({host:injected,documentId});
    await owner.createProject();owner.authorize();
    const prior=await owner.importManaged();
    const basis=await owner.controller.readSceneBasis();
    await owner.controller.createShape({objectId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab',
      generation:basis.generation,kind:'rectangle',bounds:{x:40,y:40,width:30,height:20}});
    await assert.rejects(owner.saveManaged(prior),/TEST_LOST_RESPONSE/);
    assert.equal(owner.mode,'blocked');assert.equal(attempts,1);
    await owner.close();owner=undefined;host=undefined;
    host=await createHeadlessHost({library,directory});
    const pending=await host.readStore();
    assert.equal(pending.status,'pending');assert.equal(pending.managed.sha256,prior.sha256);
    owner=await createExclusiveOwner({host,documentId});
    assert.equal(owner.mode,'blocked');await assert.rejects(owner.resume());
    const recovery=await owner.readManagedForRecovery();
    assert.deepEqual(recovery.bytes,published);
    assert.equal(recovery.managed.sha256,receipt);
    assert.equal(receipt,'sha256:'+createHash('sha256').update(published).digest('hex'));
    assert.equal(recovery.managed.version,pending.checkpoint.restore.documentRevision);
    assert(BigInt(recovery.managed.version)>BigInt(prior.version));
    assert.deepEqual(await host.readStore(),pending);assert.equal(attempts,1);
  } finally {
    if(owner)await owner.close();else if(host)await host.close();
    await rm(directory,{recursive:true,force:true});
  }
});

test('exclusive handoff, owner process restart, fencing, and return handoff', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-exclusive-')));
  let host,owner,browser,restoreHost,reopened;
  try {
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});
    await owner.beginBrowser();
    browser=await createHeadlessController({library,options});
    const before=await browser.exportSceneJson();
    assert.equal((await browser.importSceneJson({version:1,objects:[shape]}, {basis:before.basis})).status,'applied');
    const oldBrowser=browser;
    await owner.takeFromBrowser(async revision=>{const saved=await captureCheckpoint(browser,documentId,revision);await browser.close();browser=undefined;return saved;});
    await assert.rejects(oldBrowser.exportSceneJson());
    await assert.rejects(owner.controller.exportSceneJson());
    owner.authorize();
    const read=await owner.controller.exportSceneJson();assert.equal(read.scene.objects.length,1);
    const moved={...shape,transform:[1,0,0,1,40,30]};
    assert.equal((await owner.controller.applyScenePatch([{action:'update',before:shape,after:moved}],{basis:read.basis})).status,'applied');
    owner.revoke();await assert.rejects(owner.controller.exportSceneJson());
    await owner.close();owner=undefined;host=undefined;
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});
    assert.equal(owner.mode,'stored');await owner.resume();owner.authorize();
    const after=await owner.controller.exportSceneJson();assert.deepEqual(after.scene.objects[0].transform,moved.transform);
    let stopped=false;const checkpoint=await owner.giveToBrowser(()=>{stopped=true;});assert(stopped);
    await assert.rejects(owner.controller.exportSceneJson());
    restoreHost=await createHeadlessHost({library});reopened=await restoreCheckpoint(restoreHost,checkpoint,options);
    assert.deepEqual((await reopened.exportSceneJson()).scene,after.scene);
    await reopened.close();reopened=undefined;await restoreHost.close();restoreHost=undefined;
    await owner.close();owner=undefined;host=undefined;
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});
    assert.equal(owner.mode,'blocked');await assert.rejects(owner.resume());
  } finally {
    if(browser) await browser.close();if(reopened) await reopened.close();if(restoreHost) await restoreHost.close();
    if(owner) await owner.close(); else if(host) await host.close();
    await rm(directory,{recursive:true,force:true});
  }
});

test('an interrupted committed write leaves a persistent fence and is never replayed', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-unknown-')));
  let host,owner,browser,calls=0;
  try {
    host=await createHeadlessHost({library,directory});
    const injected={...host,async open(...args) {
      const actual=await host.open(...args);
      return Object.freeze({...actual,async applyScenePatch(...a) {calls++;await actual.applyScenePatch(...a);throw Error('TEST_LOST_RESPONSE');}});
    }};
    owner=await createExclusiveOwner({host:injected,documentId});await owner.beginBrowser();
    browser=await createHeadlessController({library,options});
    const read=await browser.exportSceneJson();await browser.importSceneJson({version:1,objects:[shape]},{basis:read.basis});
    await owner.takeFromBrowser(async revision=>{const saved=await captureCheckpoint(browser,documentId,revision);await browser.close();browser=undefined;return saved;});
    owner.authorize();const current=await owner.controller.exportSceneJson();
    const moved={...shape,transform:[1,0,0,1,42,30]};
    await assert.rejects(owner.controller.applyScenePatch([{action:'update',before:shape,after:moved}],{basis:current.basis}), /TEST_LOST_RESPONSE/);
    assert.equal(owner.mode,'blocked');assert.equal(calls,1);
    await owner.close();owner=undefined;host=undefined;
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});
    assert.equal(owner.mode,'blocked');await assert.rejects(owner.resume());assert.equal(calls,1);
  } finally {
    if(browser) await browser.close();if(owner) await owner.close();else if(host) await host.close();
    await rm(directory,{recursive:true,force:true});
  }
});

test('image resource survives store and owner process restart without Scene JSON', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-resource-')));
  const png=Uint8Array.from([137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,156,99,248,207,192,240,31,0,5,0,1,255,137,153,61,29,0,0,0,0,73,69,78,68,174,66,96,130]);
  let host,owner,browser,restoreHost,reopened;
  try {
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});await owner.beginBrowser();
    browser=await createHeadlessController({library,options});await browser.importImage(png,'image/png');
    await owner.takeFromBrowser(async revision=>{const saved=await captureCheckpoint(browser,documentId,revision);await browser.close();browser=undefined;return saved;});
    owner.authorize();await assert.rejects(owner.controller.exportSceneJson());
    assert.equal((await owner.controller.exportImage({format:'png'})).mimeType,'image/png');
    await owner.close();owner=undefined;host=undefined;
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});await owner.resume();owner.authorize();
    const checkpoint=await owner.giveToBrowser(()=>{});assert.equal(checkpoint.resources.length,1);
    restoreHost=await createHeadlessHost({library});reopened=await restoreCheckpoint(restoreHost,checkpoint,options);
    assert.equal((await reopened.readState()).objects,1);
    const catalog=await reopened.resources.list();assert.equal(catalog.entries.length,1);
    assert.deepEqual(await reopened.resources.readBytes(catalog.entries[0].token),png);
  } finally {
    if(browser) await browser.close();if(reopened) await reopened.close();if(restoreHost) await restoreHost.close();
    if(owner) await owner.close();else if(host) await host.close();await rm(directory,{recursive:true,force:true});
  }
});

test('durable revocation fences a concurrent grant before it can become active', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-grant-race-')));
  let host,owner,browser,release,entered;const reached=new Promise(resolve=>entered=resolve);let hold=false;
  try {
    host=await createHeadlessHost({library,directory});
    const delayed={...host,async writeStore(state){if(hold&&state.revoked===false){hold=false;entered();await new Promise(resolve=>release=resolve);}return host.writeStore(state);}};
    owner=await createExclusiveOwner({host:delayed,documentId});await owner.beginBrowser();
    browser=await createHeadlessController({library,options});
    await owner.takeFromBrowser(async revision=>{const saved=await captureCheckpoint(browser,documentId,revision);await browser.close();browser=undefined;return saved;});
    hold=true;const granting=owner.grant();await reached;const revoking=owner.revokeDurably();
    assert.throws(()=>owner.authorize(),/OWNER_UNAVAILABLE/);assert.equal(owner.authorized,false);
    release();await assert.rejects(granting,/OWNER_UNAVAILABLE/);await revoking;assert.equal(owner.authorized,false);assert.equal(owner.revoked,true);
    await owner.close();owner=undefined;host=undefined;
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});await owner.resume();
    assert.equal(owner.revoked,true);assert.throws(()=>owner.authorize(),/OWNER_UNAVAILABLE/);
  } finally {if(browser)await browser.close();if(owner)await owner.close();else if(host)await host.close();await rm(directory,{recursive:true,force:true});}
});
