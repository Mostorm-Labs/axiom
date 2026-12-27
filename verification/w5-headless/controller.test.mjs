import {test} from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {mkdtemp, realpath, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {createHeadlessController, createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {captureCheckpoint, restoreCheckpoint, validateCheckpoint} from '../../sdk/native/node/checkpoint.mjs';

const sdk = process.env.AXIOM_W5_NATIVE_SDK;
const library = sdk && path.join(sdk, 'lib/axiom.framework/axiom');
const options = {documentId:'1234567890abcdef1234567890abcdef', permission:'localSingleUser'};
const shape = {id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,
  style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};

test('native Controller uses real owner and rejects a stale foreign basis', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async () => {
  assert(path.isAbsolute(sdk));
  let first = await createHeadlessController({library, options}), second;
  try {
    assert.equal((await first.readBuildInfo()).sdkVersion, '2.10.11.0');
    const before = await first.exportSceneJson();
    const result = await first.importSceneJson({version:1,objects:[shape]}, {basis:before.basis});
    assert.equal(result.status, 'applied');
    const after = await first.exportSceneJson();
    assert.equal(after.scene.objects.length, 1);
    assert.equal(after.scene.objects[0].id, shape.id);
    await assert.rejects(first.applyScenePatch([], {basis:before.basis}));
    const image = await first.exportImage({format:'png'});
    assert.equal(image.mimeType, 'image/png');
    assert.deepEqual([...image.bytes.subarray(0,8)], [137,80,78,71,13,10,26,10]);
    const metadata = {generation:after.generation, documentRevision:'1', recoveryFrontier:[8,1,16,1,24,1]};
    const snapshot = await first.captureSnapshot(metadata);
    await first.close(); first = undefined;
    second = await createHeadlessController({library, options:{...options,restore:{documentRevision:'1',recoveryFrontier:metadata.recoveryFrontier,checkpointDigest:snapshot.checkpointDigest,resourceBinding:'1'}},snapshot:snapshot.bytes});
    const restored = await second.exportSceneJson();
    assert.deepEqual(restored.scene, after.scene);
    await assert.rejects(second.applyScenePatch([], {basis:after.basis}));
  } finally {if (first) await first.close(); if (second) await second.close();}
});

test('checkpoint captures every resource and rejects corrupted bytes', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async () => {
  const png = Uint8Array.from([137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,156,99,248,207,192,240,31,0,5,0,1,255,137,153,61,29,0,0,0,0,73,69,78,68,174,66,96,130]);
  const host = await createHeadlessHost({library}); let controller;
  try {
    controller = await host.open(options);
    await controller.importImage(png, 'image/png');
    const saved = await captureCheckpoint(controller, options.documentId, '1');
    assert.equal(saved.resources.length, 1);
    const corrupt=structuredClone(saved);corrupt.resources[0].bytes='AAAA';
    await assert.rejects(validateCheckpoint(corrupt, options.documentId), /CHECKPOINT_INVALID/);
    await controller.close(); controller=undefined;
    const missing=structuredClone(saved);missing.resources=[];
    await assert.rejects(restoreCheckpoint(host,missing,options), /RESOURCE_MISMATCH/);
    controller = await restoreCheckpoint(host, saved, options);
    assert.equal((await controller.readState()).objects,1);
    assert.equal((await controller.resources.list()).entries.length,1);
  } finally {if(controller) await controller.close(); await host.close();}
});

test('owner process holds the storage lock throughout the native Session', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async () => {
  const directory = await realpath(await mkdtemp(path.join(tmpdir(), 'axiom-w5-owner-')));
  let host, controller, replacement;
  try {
    host = await createHeadlessHost({library, directory});
    await host.writeStore({version:1, value:'fixture'});
    controller = await host.open(options);
    await assert.rejects(createHeadlessHost({library, directory}));
    await assert.rejects(host.close(), /SESSION_ACTIVE/);
    assert.equal((await controller.readState()).documentId, options.documentId);
    await controller.close(); controller = undefined;
    await host.close(); host = undefined;
    replacement = await createHeadlessHost({library, directory});
    assert.deepEqual(await replacement.readStore(), {version:1, value:'fixture'});
  } finally {
    if (controller) await controller.close();
    if (host) await host.close();
    if (replacement) await replacement.close();
    await rm(directory, {recursive:true,force:true});
  }
});
