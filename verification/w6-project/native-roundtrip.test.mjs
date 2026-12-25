import test from 'node:test';
import assert from 'node:assert/strict';
import {readFile,mkdtemp,realpath,rm} from 'node:fs/promises';
import {createHash} from 'node:crypto';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {captureProjectBundle,openProjectBundle} from '../../sdk/native/node/project-bundle.mjs';
import {createExclusiveOwner} from '../../packages/axiom-mcp/headless/owner.mjs';

const sdk=process.env.AXIOM_W6_NATIVE_SDK, sample=process.env.AXIOM_W6_PROJECT_SAMPLE;
const digest=bytes=>createHash('sha256').update(bytes).digest('hex');
const fontId='0202fc00000000000000000000000000';
test('actual AXMB sample opens, edits, captures and reopens in Native', {skip:(!sdk || !sample) && 'set AXIOM_W6_NATIVE_SDK and AXIOM_W6_PROJECT_SAMPLE'}, async()=>{
  const source=new Uint8Array(await readFile(sample)), sourceHash=digest(source);
  const library=path.join(sdk,'lib/axiom.framework/axiom');let host,controller,reopened;
  try {
    host=await createHeadlessHost({library});
    const opened=await openProjectBundle(host,source,{resolveResource:async entry=>entry.resourceId===fontId
      ? new Uint8Array(await readFile(new URL('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url))) : undefined});
    controller=opened.controller;
    const before=await controller.readState();assert.equal(before.objects,2);
    const created=await controller.createShape({kind:'rectangle',bounds:{x:40,y:40,width:40,height:30}});
    const expected=await controller.readShape(created.objectId), state=await controller.readState();assert.equal(state.objects,3);
    const resources=(await controller.resources.list()).entries.map(({resourceId,sha256})=>({resourceId,sha256}));
    const image=await controller.exportImage({format:'png'});
    const bytes=await captureProjectBundle(controller,before.documentId,'4',opened.project);
    await controller.close();controller=undefined;await host.close();host=undefined;
    host=await createHeadlessHost({library});reopened=(await openProjectBundle(host,bytes)).controller;
    assert.equal((await reopened.readState()).objects,3);
    const shape=await reopened.readShape(created.objectId);
    assert.deepEqual({...shape,generation:undefined},{...expected,generation:undefined});
    assert.deepEqual((await reopened.resources.list()).entries.map(({resourceId,sha256})=>({resourceId,sha256})),resources);
    assert.equal(digest((await reopened.exportImage({format:'png'})).bytes),digest(image.bytes));
    assert.equal(digest(await readFile(sample)),sourceHash);
  } finally {if(controller)await controller.close();if(reopened)await reopened.close();if(host)await host.close().catch(()=>{});}
});

test('exclusive owner persists AXMB source and resources through restart', {skip:(!sdk || !sample) && 'set AXIOM_W6_NATIVE_SDK and AXIOM_W6_PROJECT_SAMPLE'}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-owner-')));
  const source=new Uint8Array(await readFile(sample)), library=path.join(sdk,'lib/axiom.framework/axiom');
  let host,owner,review,reviewHost;
  try {
    host=await createHeadlessHost({library,directory});
    owner=await createExclusiveOwner({host,documentId:'481914a27d4e4ea882028dd146bd0123'});
    const opening=owner.openProject(source,async entry=>entry.resourceId===fontId
      ? new Uint8Array(await readFile(new URL('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url))) : undefined);
    await assert.rejects(owner.openProject(source),/OWNER_UNAVAILABLE/);
    await opening;
    await assert.rejects(owner.openProject(source),/OWNER_UNAVAILABLE/);
    owner.authorize();const png=digest((await owner.controller.exportImage({format:'png'})).bytes);
    await owner.close();owner=host=undefined;
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId:'481914a27d4e4ea882028dd146bd0123'});
    await owner.resume();owner.authorize();
    const saved=await owner.exportProject();assert.equal(digest((await owner.controller.exportImage({format:'png'})).bytes),png);
    await owner.close();owner=host=undefined;
    reviewHost=await createHeadlessHost({library});review=(await openProjectBundle(reviewHost,saved)).controller;
    assert.equal((await review.readState()).objects,2);assert.equal(digest((await review.exportImage({format:'png'})).bytes),png);
    assert.equal(digest(await readFile(sample)),digest(source));
  } finally {if(review)await review.close();if(reviewHost)await reviewHost.close().catch(()=>{});if(owner)await owner.close();else if(host)await host.close();await rm(directory,{recursive:true,force:true});}
});

test('corrupted snapshot is rejected without changing the source', {skip:(!sdk || !sample) && 'set AXIOM_W6_NATIVE_SDK and AXIOM_W6_PROJECT_SAMPLE'}, async()=>{
  const source=new Uint8Array(await readFile(sample)), before=digest(source), corrupt=source.slice();
  const view=new DataView(corrupt.buffer),offset=12+view.getUint32(8)+4;corrupt[offset]^=255;
  const host=await createHeadlessHost({library:path.join(sdk,'lib/axiom.framework/axiom')});
  try {await assert.rejects(openProjectBundle(host,corrupt),/PROJECT_SNAPSHOT_REJECTED/);}
  finally {await host.close().catch(()=>{});}
  assert.equal(digest(await readFile(sample)),before);
});

test('interrupted project export fences the owner and leaves its input intact', {skip:!sdk && 'set AXIOM_W6_NATIVE_SDK'}, async()=>{
  const library=path.join(sdk,'lib/axiom.framework/axiom'),documentId='1234567890abcdef1234567890abcdef';
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-interrupt-')));let host,controller,owner;
  try {
    host=await createHeadlessHost({library});controller=await host.open({documentId,permission:'localSingleUser'});
    await controller.createShape({kind:'rectangle',bounds:{x:0,y:0,width:20,height:20}});
    const input=await captureProjectBundle(controller,documentId,'1'),original=digest(input);
    await controller.close();controller=undefined;await host.close();host=undefined;
    host=await createHeadlessHost({library,directory});let writes=0;
    const injected={...host,async writeStore(record){if(++writes===2)throw Error('TEST_WRITE_INTERRUPTED');return host.writeStore(record);}};
    owner=await createExclusiveOwner({host:injected,documentId});await owner.openProject(input);owner.authorize();
    await assert.rejects(owner.exportProject(),/TEST_WRITE_INTERRUPTED/);assert.equal(owner.mode,'blocked');
    assert.equal(digest(input),original);await assert.rejects(owner.controller.exportImage({format:'png'}),/OWNER_UNAVAILABLE/);
  } finally {if(controller)await controller.close();if(owner)await owner.close();else if(host)await host.close();await rm(directory,{recursive:true,force:true});}
});
