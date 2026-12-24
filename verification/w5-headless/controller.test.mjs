import {test} from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {createHeadlessController} from '../../sdk/native/node/controller.mjs';

const sdk = process.env.AXIOM_W5_NATIVE_SDK;
const library = sdk && path.join(sdk, 'lib/axiom.framework/axiom');
const options = {documentId:'1234567890abcdef1234567890abcdef', permission:'localSingleUser'};
const shape = {id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,
  style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};

test('native Controller uses real owner and rejects a stale foreign basis', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK'}, async () => {
  assert(path.isAbsolute(sdk));
  let first = await createHeadlessController({library, options}), second;
  try {
    assert.equal((await first.readBuildInfo()).sdkVersion, '2.9.0.0');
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
