import assert from 'node:assert/strict';
import test from 'node:test';
import {createHash} from 'node:crypto';
import {gzipSync, gunzipSync} from 'node:zlib';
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
  assert.equal(board.header.version, 2);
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

const bundledBytes = Uint8Array.from({length: 8192}, (_, i) => i % 251);
const bundleSha = 'sha256:' + createHash('sha256').update(bundledBytes).digest('hex');
const fontIds = ['01000000000000000000000000000000', '02000000000000000000000000000000'];
const customId = '03000000000000000000000000000000';
const customBytes = Uint8Array.of(7, 120, 90);
const customSha = 'sha256:' + createHash('sha256').update(customBytes).digest('hex');
const longSnapshot = new Uint8Array(4096).fill(37);
const makeFont = (resourceId, sha256, bytes) => ({
  resourceId, byteLength: String(bytes.byteLength), sha256, kind: 2, token: {resourceId},
});
const fonts = new Map([[bundleSha, {byteLength: bundledBytes.byteLength, read: async () => bundledBytes}]]);

function fontRuntime() {
  const owner = runtime();
  const entries = [...fontIds.map(id => makeFont(id, bundleSha, bundledBytes)),
    makeFont(customId, customSha, customBytes)];
  owner.captureSnapshot = async ({generation}) => ({generation, checkpointDigest, bytes: longSnapshot});
  owner.resources.list = () => ({revision: '11', binding: '1', entries});
  owner.resources.receipt = id => ({
    state: 3, byteLength: Number(entries.find(entry => entry.resourceId === id).byteLength),
  });
  owner.resources.readBytes = token => {
    assert.equal(token.resourceId, customId, 'bundled font bytes must stay out of capture');
    return customBytes;
  };
  return owner;
}

function container(header, ...parts) {
  const metadata = Buffer.from(JSON.stringify(header));
  const prefix = Buffer.alloc(12);
  prefix.write('AXIOMDBG');
  prefix.writeUInt32LE(metadata.length, 8);
  return new Blob([prefix, metadata, ...parts]);
}

test('only embeds external fonts, and restores both IDs of the same bundled font', async () => {
  const owner = fontRuntime();
  const file = await captureBoardFile(owner, 'high', {fonts});
  const board = await readBoardFile(file);
  assert.equal(board.header.snapshotEncoding, 'gzip');
  assert.deepEqual(new Uint8Array(await board.snapshot.arrayBuffer()), longSnapshot);
  assert(file.size < longSnapshot.byteLength, 'no duplicate font payloads and compressed snapshot');
  for (const id of fontIds) assert.equal(board.resources.get(id).builtinSha256, bundleSha);
  assert.deepEqual(new Uint8Array(await board.resources.get(customId).arrayBuffer()), customBytes);

  const target = fontRuntime();
  const published = new Map();
  target.resources.token = resourceId => ({resourceId, owner: 'restoring'});
  target.resources.publish = async (token, bytes) => {
    assert.equal(token.owner, 'restoring');
    published.set(token.resourceId, bytes);
  };
  await assert.rejects(restoreBoardResources(target, board), {code: 'DEBUG_BUILTIN_FONT_UNAVAILABLE'});
  assert.equal(published.size, 0);
  await restoreBoardResources(target, board, fonts);
  assert.deepEqual(published, new Map([...fontIds.map(id => [id, bundledBytes]), [customId, customBytes]]));

  const changed = target.resources.list;
  target.resources.list = () => {
    const catalog = changed();
    return {...catalog, entries: [{...catalog.entries[0], sha256: customSha}, ...catalog.entries.slice(1)]};
  };
  await assert.rejects(restoreBoardResources(target, board, fonts), {code: 'DEBUG_RESOURCE_MISMATCH'});
});

test('cache profile replacement reloads retained fonts and leaves unloaded fonts deferred', async () => {
  const owner = fontRuntime();
  owner.resources.receipt = async () => null;
  owner.text = {fontStatus: async id => ({
    id, family: id === fontIds[0] ? 'Retained Font' : '', revision: '1',
    contentHash: bundleSha, byteLength: 0, status: 0, diagnostic: '', fallback: null,
  })};
  const bytes = await boardFiles.captureBoardBytes(owner, 'ultra', 2, {fonts});
  const board = await boardFiles.readBoardBytes(bytes);
  assert.equal(board.header.cacheProfile, 'ultra');
  const target = fontRuntime();
  const published = new Map();
  target.resources.token = resourceId => ({resourceId});
  target.resources.publish = async ({resourceId}, payload) => published.set(resourceId, payload);
  await restoreBoardResources(target, board, fonts);
  assert.deepEqual([...published.keys()], [fontIds[0], customId]);
  assert.deepEqual(published.get(fontIds[0]), bundledBytes);
  assert.deepEqual(published.get(customId), customBytes);
  owner.resources.receipt = async () => ({state: 4, byteLength: bundledBytes.byteLength});
  await assert.rejects(boardFiles.captureBoardBytes(owner, 'ultra', 2, {fonts}), {code: 'DEBUG_RESOURCE_UNAVAILABLE'});
});

test('imports legacy version 1 including embedded fonts', async () => {
  const owner = runtime();
  const modern = await readBoardFile(await captureBoardFile(owner));
  const legacy = {...modern.header, version: 1, resources: [{
    id: fontIds[0], byteLength: bundledBytes.byteLength,
  }]};
  delete legacy.snapshotEncoding;
  delete legacy.snapshotStoredBytes;
  const board = await readBoardFile(container(legacy, snapshotBytes, bundledBytes));
  assert.equal(board.header.version, 1);
  assert.deepEqual(new Uint8Array(await board.snapshot.arrayBuffer()), snapshotBytes);
  assert.deepEqual(new Uint8Array(await board.resources.get(fontIds[0]).arrayBuffer()), bundledBytes);
});

test('gzip works across the native adapter and Web, rejecting corruption and excess output', async () => {
  const compression = {
    gzip: async bytes => gzipSync(bytes),
    gunzip: async (bytes, size) => gunzipSync(bytes, {maxOutputLength: size}),
  };
  const options = {fonts, compression};
  const bytes = await boardFiles.captureBoardBytes(fontRuntime(), 'high', 2, options);
  const web = await readBoardFile(new Blob([bytes]));
  assert.equal(web.header.snapshotEncoding, 'gzip');
  assert.deepEqual(new Uint8Array(await web.snapshot.arrayBuffer()), longSnapshot);
  const fromWeb = await captureBoardFile(fontRuntime(), 'high', {fonts});
  const native = await boardFiles.readBoardBytes(new Uint8Array(await fromWeb.arrayBuffer()), compression);
  assert.deepEqual(new Uint8Array(await native.snapshot.arrayBuffer()), longSnapshot);

  const header = {...web.header, snapshotBytes: 1, resources: []};
  const compressed = gzipSync(longSnapshot);
  header.snapshotStoredBytes = compressed.byteLength;
  await assert.rejects(readBoardFile(container(header, compressed)), {code: 'INVALID_DEBUG_FILE'});
  header.snapshotBytes = longSnapshot.byteLength;
  compressed[compressed.byteLength - 8] ^= 1; // Invalid gzip checksum.
  await assert.rejects(readBoardFile(container(header, compressed)), {code: 'INVALID_DEBUG_FILE'});
});
