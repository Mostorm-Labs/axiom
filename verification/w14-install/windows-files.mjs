// Run from a fresh npm consumer with the installed packages, never against a user grant.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {spawnSync} from 'node:child_process';
import {link, mkdir, readFile, readdir, rename, symlink, writeFile} from 'node:fs/promises';
import path from 'node:path';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StdioClientTransport} from '@modelcontextprotocol/sdk/client/stdio.js';

assert.equal(process.platform, 'win32');
const server = path.resolve('node_modules/@mostorm/axiom-mcp/dist/server.js');
const root = path.resolve('Windows 场景');
await mkdir(root);
const source = 'board.axiom.json', output = 'other.axiom.json';
const file = path.join(root, source), saved = path.join(root, output);
const hash = b => createHash('sha256').update(b).digest('hex');
const args = (dir, target, dest) => [server, '--directory', dir, '--target', target, ...(dest ? ['--output', dest] : [])];
const call = (client, name, input = {}) => client.callTool({name, arguments: input});
const value = reply => { assert(!reply.isError, reply.content[0].text); return JSON.parse(reply.content[0].text); };
function error(reply, code) {
  assert.equal(reply.isError, true);
  assert.equal(reply.content[0].text, code);
}
function refuse(dir, target, dest) {
  const p = spawnSync(process.execPath, args(dir, target, dest), {input: '', windowsHide: true});
  assert.ifError(p.error);
  assert.equal(p.status, 1);
}
const clients = [];
async function connect(dir, target, dest) {
  const c = new Client({name: 'w14-installed-files', version: '1'});
  clients.push(c);
  await c.connect(new StdioClientTransport({command: process.execPath, args: args(dir, target, dest), stderr: 'inherit'}));
  return c;
}

try {
  refuse(root, source, 'BOARD.axiom.json');
  refuse(root, 'NUL.axiom.json');
  refuse(root, '../outside.axiom.json');
  const first = await connect(root, source, output);
  assert.equal(value(await call(first, 'create_board')).status, 'saved');
  const original = await readFile(file);
  assert.deepEqual(JSON.parse(original), {version: 1, objects: []});
  error(await call(first, 'create_board'), 'OUTPUT_EXISTS');
  const second = await connect(root, source, output);
  const a = value(await call(first, 'open_board')), b = value(await call(second, 'open_board'));
  assert.equal(a.sourceVersion, hash(original));
  assert.notEqual(a.revision, b.revision);
  error(await call(second, 'save_as', {revision: a.revision}), 'STALE');
  const race = await Promise.all([call(first, 'save_as', {revision: a.revision}), call(second, 'save_as', {revision: b.revision})]);
  assert.equal(race.filter(r => !r.isError).length, 1);
  error(race.find(r => r.isError), 'OUTPUT_EXISTS');
  const published = await readFile(saved);
  assert.deepEqual(JSON.parse(published), a.scene);
  error(await call(first, 'save_as', {revision: a.revision}), 'OUTPUT_EXISTS');
  assert.deepEqual(await readFile(saved), published);
  assert.deepEqual(await readFile(file), original);
  const noOutput = await connect(root, output);
  const reopened = value(await call(noOutput, 'open_board'));
  assert.deepEqual(reopened.scene, a.scene);
  error(await call(noOutput, 'save_as', {revision: reopened.revision}), 'OUTPUT_NOT_AUTHORIZED');

  const bad = path.join(root, 'bad.axiom.json');
  const read = await connect(root, path.basename(bad));
  const limit = 8 * 1024 * 1024;
  const full = Buffer.concat([original, Buffer.alloc(limit - original.length, 32)]);
  await writeFile(bad, full, {flag: 'wx'});
  const exact = value(await call(read, 'open_board'));
  assert.equal(exact.sourceVersion, hash(full));
  for (const [bytes, code] of [[Buffer.alloc(limit + 1), 'FILE_TOO_LARGE'], [Buffer.of(255), 'INVALID_JSON'],
    [Buffer.from('{"nested":{"key":0,"key":1}}'), 'DUPLICATE_KEY']]) {
    await writeFile(bad, bytes);
    error(await call(read, 'open_board'), code);
    assert.deepEqual(value(await call(read, 'query_draft')), {scene: exact.scene, revision: exact.revision});
    assert.deepEqual(await readFile(bad), bytes);
  }
  await writeFile(bad, original);
  assert.equal(value(await call(read, 'check_source', {sourceVersion: exact.sourceVersion})).matches, false);

  const alias = path.join(root, 'alias.axiom.json');
  await link(bad, alias);
  error(await call(read, 'query_board'), 'INVALID_FILE');
  const junction = path.join(root, 'junction.axiom.json'), outside = path.join(root, 'other');
  await mkdir(outside);
  await mkdir(path.join(outside, 'child'));
  await symlink(outside, junction, 'junction');
  refuse(path.join(junction, 'child'), source);
  const blocked = await connect(root, path.basename(junction));
  error(await call(blocked, 'query_board'), 'INVALID_FILE');
  assert((await call(blocked, 'create_board')).isError);
  const grant = path.join(root, 'grant'), moved = path.join(root, 'moved');
  await mkdir(grant);
  const bound = await connect(grant, source);
  await rename(grant, moved);
  await mkdir(grant);
  error(await call(bound, 'create_board'), 'AUTHORIZED_DIRECTORY_CHANGED');
  assert.deepEqual(await readdir(grant), []);
  assert.deepEqual(await readdir(moved), []);
  assert.deepEqual(await readdir(outside), ['child']);
  assert.deepEqual(await readFile(alias), original);
  assert.deepEqual(await readFile(file), original);
  assert.deepEqual(await readFile(saved), published);
  assert(!(await readdir(root)).some(p => p.startsWith('.axiom-mcp-')));
  console.log('PASS installed Windows file grants, limits, UTF-8, duplicate keys, revisions, exclusive publication, aliases and directory replacement');
} finally {
  await Promise.all(clients.map(client => client.close()));
}
