import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createRequire} from 'node:module';
import {copyFile, mkdtemp, readFile, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {performance} from 'node:perf_hooks';

const require = createRequire(new URL('../../packages/axiom-mcp/package.json', import.meta.url));
const {Client} = await import(require.resolve('@modelcontextprotocol/sdk/client/index.js'));
const {StdioClientTransport} = await import(require.resolve('@modelcontextprotocol/sdk/client/stdio.js'));
const {createLiveBridge} = await import('../../packages/axiom-mcp/dist/index.js');
const server = fileURLToPath(new URL('../../packages/axiom-mcp/dist/server.js', import.meta.url));
const host = fileURLToPath(new URL('./mock-host.mjs', import.meta.url));
const fixture = new URL('../../packages/axiom-mcp/test/assets/login.axiom.json', import.meta.url);

async function connect(args) {
  const client = new Client({name: 'p0-integration', version: '1'});
  await client.connect(new StdioClientTransport({command: process.execPath, args, stderr: 'pipe'}));
  return client;
}
async function call(client, name, args = {}) {
  return client.callTool({name, arguments: args});
}
function value(result) {
  assert.notEqual(result.isError, true, result.content?.[0]?.text);
  return JSON.parse(result.content.find(part => part.type === 'text').text);
}

test('real MCP stdio to mocked SDK: basis, patch, screenshot and revoke', async () => {
  const client = await connect([host]);
  try {
    const read = value(await call(client, 'live_read'));
    assert.equal(read.basis.stamp, '18446744073709551615');
    const changed = value(await call(client, 'live_patch', {basis: read.basis, changes: []}));
    assert.equal(changed.status, 'applied');
    assert.equal((await call(client, 'live_patch', {basis: read.basis, changes: []})).isError, true);
    const image = await call(client, 'live_screenshot');
    assert.equal(image.content[0].mimeType, 'image/png');
    assert.deepEqual([...Buffer.from(image.content[0].data, 'base64')], [137,80,78,71,13,10,26,10]);
    assert.equal(value(image).generation, changed.basis.generation);
    await call(client, 'test_revoke');
    assert.equal((await call(client, 'live_read')).isError, true);
    assert.equal((await call(client, 'live_patch', {basis: changed.basis, changes: []})).isError, true);
  } finally { await client.close(); }
});

test('queue failure recovers; revocation denies work queued behind admitted work', async () => {
  let release, started;
  const gate = new Promise(resolve => { release = resolve; });
  const entering = new Promise(resolve => { started = resolve; });
  let attempts = 0;
  const bridge = createLiveBridge({
    async exportSceneJson() { attempts++; if (attempts === 1) throw Error('injected'); started(); await gate; return 'complete'; },
    async importSceneJson() {}, async applyScenePatch() {},
  }, () => true);
  await assert.rejects(bridge.read(), /injected/);
  const admitted = bridge.read();
  await entering;
  const queued = bridge.read();
  bridge.revoke();
  release();
  assert.equal(await admitted, 'complete');
  await assert.rejects(queued, /LIVE_ACCESS_DENIED/);
  assert.equal(attempts, 2);
});

test('mock bridge preserves partial result and rejects invalid screenshots', async () => {
  const partial = {status: 'partial', results: [{status: 'applied'}, {status: 'rejected'}]};
  const runtime = {async exportSceneJson() {}, async importSceneJson() {}, async applyScenePatch() { return partial; },
    async exportImage() { return {mimeType: 'image/jpeg', bytes: new Uint8Array(1)}; }};
  const bridge = createLiveBridge(runtime, () => true);
  assert.deepEqual(await bridge.patch([], {complete: 'opaque'}), partial);
  await assert.rejects(bridge.screenshot(), /LIVE_SCREENSHOT_INVALID_OR_TOO_LARGE/);
  runtime.exportImage = async () => ({mimeType: 'image/png', bytes: new Uint8Array(8 * 1024 * 1024 + 1)});
  await assert.rejects(bridge.screenshot(), /LIVE_SCREENSHOT_INVALID_OR_TOO_LARGE/);
});

test('stdio close rejects an outstanding request', async () => {
  const client = await connect([host]);
  const pending = call(client, 'test_block');
  // Attach the rejection observer before closing, without waiting for a reply.
  const rejected = assert.rejects(pending);
  await client.close();
  await rejected;
});

test('stdio file batch limits, stale concurrency and timing', async () => {
  const dir = await mkdtemp(path.join(tmpdir(), 'axiom-p0-batch-'));
  const client = await connect([server, '--directory', dir, '--target', 'board.axiom.json']);
  try {
    const object = JSON.parse(await readFile(fixture, 'utf8')).objects[0];
    const initial = value(await call(client, 'new_board'));
    const changes = Array.from({length: 4096}, (_, index) => ({action: 'add', after: {...object, id: (index + 1).toString(16).padStart(32, '0')}}));
    const start = performance.now();
    const applied = value(await call(client, 'patch_board', {revision: initial.revision, changes}));
    const elapsed = performance.now() - start;
    assert.equal(applied.results.length, 4096);
    assert.equal(applied.results[0].status, 'applied');
    assert.ok(applied.results.every(item => item.status === 'applied'));
    const before = value(await call(client, 'query_draft'));
    assert.equal((await call(client, 'patch_board', {revision: before.revision, changes: [...changes, changes[0]]})).isError, true);
    assert.deepEqual(value(await call(client, 'query_draft')), before);
    const selected = changes[0].after;
    const replacement = {...selected, transform: [...selected.transform]};
    replacement.transform[4] += 1;
    const args = {revision: before.revision, changes: [{action: 'update', before: selected, after: replacement}]};
    const results = await Promise.all([call(client, 'patch_board', args), call(client, 'patch_board', args)]);
    assert.equal(results.filter(result => result.isError !== true).length, 1);
    assert.equal(results.filter(result => result.isError === true).length, 1);
    const final = value(await call(client, 'query_draft')).scene.objects;
    assert.equal(final.length, 4096);
    assert.deepEqual(final[0], replacement);
    assert.deepEqual(final.slice(1), changes.slice(1).map(change => change.after));
    console.log(`batch 4096 distinct operations: ${elapsed.toFixed(1)} ms (local observation, no threshold)`);
  } finally { await client.close(); await rm(dir, {recursive: true, force: true}); }
});

test('optional local 325-object file read, save and reopen', {skip: !process.env.AXIOM_P0_LOCAL_FIXTURE && 'set AXIOM_P0_LOCAL_FIXTURE to opt in'}, async () => {
  const source = process.env.AXIOM_P0_LOCAL_FIXTURE;
  const original = await readFile(source);
  const parsed = JSON.parse(original);
  assert.equal(parsed.objects.length, 325);
  const dir = await mkdtemp(path.join(tmpdir(), 'axiom-p0-file-'));
  await copyFile(source, path.join(dir, 'source.axiom.json'));
  const client = await connect([server, '--directory', dir, '--target', 'source.axiom.json', '--output', 'result.axiom.json']);
  try {
    const start = performance.now();
    const opened = value(await call(client, 'open_board'));
    assert.deepEqual(opened.scene, parsed);
    const before = parsed.objects.find(object => Array.isArray(object.transform));
    assert.ok(before);
    const after = {...before, transform: [...before.transform]};
    after.transform[4] += 1;
    const modified = value(await call(client, 'patch_board', {revision: opened.revision, changes: [{action: 'update', before, after}]}));
    const expected = {...parsed, objects: parsed.objects.map(object => object.id === before.id ? after : object)};
    value(await call(client, 'save_as', {revision: modified.revision}));
    assert.deepEqual(JSON.parse(await readFile(path.join(dir, 'result.axiom.json'), 'utf8')), expected);
    await copyFile(path.join(dir, 'result.axiom.json'), path.join(dir, 'source.axiom.json'));
    assert.deepEqual(value(await call(client, 'open_board')).scene, expected);
    assert.deepEqual(await readFile(source), original);
    console.log(`325-object open/save/reopen: ${(performance.now()-start).toFixed(1)} ms (local observation, no threshold)`);
  } finally { await client.close(); await rm(dir, {recursive: true, force: true}); }
});
