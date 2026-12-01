import assert from 'node:assert/strict';
import test from 'node:test';
import {captureBoardFile, readBoardFile, restoreBoardResources} from './board-file.mjs';
import * as boardFiles from './board-file.mjs';

const documentId = '0123456789abcdef0123456789abcdef';
const imageId = 'fedcba9876543210fedcba9876543210';
const checkpointDigest = Array.from({length: 32}, (_, i) => i);
const snapshotBytes = Uint8Array.of(3, 0, 42);
const imageBytes = Uint8Array.of(0, 255, 1, 128);
const state = {
  documentId, generation: '9007199254740993', activeContacts: 0, text: {phase: 0},
  camera: {scale: 1.5, x: -5, y: 80}, surface: {width: 800, height: 600},
};

function runtime() {
  return {
    readState: () => state,
    readBuildInfo: () => ({sdkVersion: '1.0.0.0', sourceRevision: 'a'.repeat(40), platform: 'web', dirty: false}),
    captureSnapshot: async ({generation}) => {
      assert.equal(generation, state.generation);
      return {generation, checkpointDigest, bytes: snapshotBytes};
    },
    resources: {
      list: () => ({revision: '11', binding: '1', entries: [
        {resourceId: imageId, byteLength: '4', token: {resourceId: imageId}},
      ]}),
      readBytes: () => imageBytes,
    },
  };
}

test('round-trip preserves lossless identity, camera, Snapshot and binary resource bytes', async () => {
  const file = await captureBoardFile(runtime());
  const board = await readBoardFile(file);
  assert.equal(board.header.version, 1);
  assert.equal(board.header.documentId, documentId);
  assert.equal(board.header.generation, '9007199254740993');
  assert.deepEqual(board.header.camera, {scale: 1.5, x: -5, y: 80});
  assert.deepEqual(board.header.checkpointDigest, checkpointDigest);
  assert.deepEqual(new Uint8Array(await board.snapshot.arrayBuffer()), snapshotBytes);

  const owner = runtime();
  const token = {owner: 'new-runtime', resourceId: imageId};
  owner.resources.list = () => ({revision: '11', binding: '2', entries: [
    {resourceId: imageId, byteLength: '4', token},
  ]});
  owner.resources.token = () => token;
  let delivered;
  owner.resources.publish = async (binding, bytes) => { delivered = {binding, bytes}; };
  await restoreBoardResources(owner, board);
  assert.deepEqual(delivered, {binding: token, bytes: imageBytes});
});

test('an async RN Controller exports the same container Web can read and imports Web files', async () => {
  const native = runtime();
  native.readState = async () => state;
  native.readBuildInfo = async () => ({sdkVersion: '1.0.0.0', sourceRevision: 'b'.repeat(40), platform: '原生', dirty: true});
  native.resources.list = async () => runtime().resources.list();
  native.resources.readBytes = async () => imageBytes;
  const bytes = await boardFiles.captureBoardBytes(native, 'medium', 2);
  const webBoard = await readBoardFile(new Blob([bytes]));
  assert.equal(webBoard.header.source.platform, '原生');
  assert.equal(webBoard.header.surface.dpr, 2);
  assert.equal(webBoard.header.cacheProfile, 'medium');
  assert.deepEqual(new Uint8Array(await webBoard.snapshot.arrayBuffer()), snapshotBytes);
  const webFile = await captureBoardFile(runtime());
  const nativeBoard = await boardFiles.readBoardBytes(new Uint8Array(await webFile.arrayBuffer()));
  assert.equal(nativeBoard.header.documentId, documentId);
  assert.deepEqual(new Uint8Array(await nativeBoard.resources.get(imageId).arrayBuffer()), imageBytes);
  let delivered;
  native.resources.token = async id => ({resourceId: id});
  native.resources.publish = async (token, bytes) => {delivered = {token, bytes};};
  await restoreBoardResources(native, nativeBoard);
  assert.deepEqual(delivered, {token: {resourceId: imageId}, bytes: imageBytes});
  await assert.rejects(boardFiles.readBoardBytes(bytes.subarray(0, bytes.length - 1)), {code: 'INVALID_DEBUG_FILE'});
});

test('rejects truncated files and resource manifests with omitted binary parts', async () => {
  const file = await captureBoardFile(runtime());
  await assert.rejects(readBoardFile(file.slice(0, file.size - 1)), {code: 'INVALID_DEBUG_FILE'});
  const parsed = await readBoardFile(file);
  const newOwner = runtime();
  newOwner.resources.list = () => ({entries: []});
  await assert.rejects(restoreBoardResources(newOwner, parsed), {code: 'DEBUG_RESOURCE_MISMATCH'});
});

test('restores each resource using the binding current at publication', async () => {
  const owner = runtime();
  const ids = [imageId, documentId];
  const board = {resources: new Map(ids.map(id => [id, new Blob([imageBytes])]))};
  let request = 1;
  owner.resources.list = () => ({entries: ids.map(id => ({
    resourceId: id, byteLength: '4', token: {id, request},
  }))});
  owner.resources.token = id => ({id, request});
  owner.resources.publish = async (token, bytes) => {
    assert.deepEqual(bytes, imageBytes);
    assert.deepEqual(token, {id: ids[request - 1], request});
    ++request;
  };
  await restoreBoardResources(owner, board);
  assert.equal(request, 3);
});

test('rejects pending edits or a checkpoint that raced with another generation', async () => {
  const active = runtime();
  active.readState = () => ({...state, activeContacts: 1});
  await assert.rejects(captureBoardFile(active), {code: 'DEBUG_BOARD_BUSY'});
  const stale = runtime();
  stale.captureSnapshot = async () => ({generation: '2', checkpointDigest, bytes: snapshotBytes});
  await assert.rejects(captureBoardFile(stale), {code: 'DEBUG_BOARD_BUSY'});
});
