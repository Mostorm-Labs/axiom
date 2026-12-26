// Independent official MCP SDK client for the file-authorized server.
import assert from 'node:assert/strict';
import {mkdtemp, readFile, rm, writeFile} from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
import {createHash} from 'node:crypto';

const [sdkDir, fixture, binaryArg, repository, candidate, oldCli] = process.argv.slice(2);
if (!sdkDir || !fixture || !binaryArg || !repository || !candidate || !oldCli) throw Error('usage: node native-file-client.mjs <MCP SDK root> <synthetic scene> <packaged executable> <repo> <candidate> <old-cli-dir>');
for (const p of [repository,candidate,oldCli]) if (!path.isAbsolute(p) || /[\"\\\n\r]/.test(p)) throw Error('invalid sandbox path');
const {Client} = await import(pathToFileURL(path.join(sdkDir, 'dist/esm/client/index.js')));
const {StdioClientTransport} = await import(pathToFileURL(path.join(sdkDir, 'dist/esm/client/stdio.js')));
const binary = await import('node:fs/promises').then(fs => fs.realpath(binaryArg));
for (const p of [binary,repository,candidate,oldCli]) {
  if (await import('node:fs/promises').then(fs => fs.realpath(p)) !== p || /["\\\n\r]/.test(p)) throw Error('invalid canonical path');
}
if (!candidate.startsWith(repository+path.sep) || !oldCli.startsWith(repository+path.sep) ||
    !(binary.startsWith(candidate+path.sep) || binary.startsWith(oldCli+path.sep))) throw Error('invalid authorization scope');
const directory = await mkdtemp(path.join(os.tmpdir(), '画布-c1-sdk-'));
const absoluteDir = await import('node:fs/promises').then(fs => fs.realpath(directory));
const scene = JSON.parse(await readFile(fixture, 'utf8'));
const profile = `(version 1)(allow default)(deny network*)(deny file-read-data (subpath "${repository}"))(allow file-read-data (subpath "${candidate}"))(allow file-read-data (subpath "${oldCli}"))(deny process-exec)(allow process-exec (literal "${binary}"))`;
const parse = result => JSON.parse(result.content[0].text);
async function connect(target, output) {
  const args = ['-p', profile, binary, 'mcp', '--directory', absoluteDir, '--target', target];
  if (output) args.push('--output', output);
  const client = new Client({name:'c1-official-file-client', version:'1'});
  await client.connect(new StdioClientTransport({command:'/usr/bin/sandbox-exec', args, stderr:'pipe'}));
  return client;
}
const call = (client, name, args={}) => client.callTool({name, arguments:args});
let completed = false;
try {
  const created = await connect('empty.axiom.json');
  try {
    let result = await call(created, 'create_board'); assert(!result.isError);
    assert.deepEqual(JSON.parse(await readFile(path.join(directory, 'empty.axiom.json'))), {version:1,objects:[]});
    result = await call(created, 'create_board'); assert(result.isError);
    assert.deepEqual(parse(await call(created, 'query_board')), {version:1,objects:[]});
  } finally { await created.close(); }
  const source = path.join(directory, 'input.axiom.json');
  const sourceBytes = Buffer.from(JSON.stringify(scene));
  await writeFile(source, sourceBytes);
  const client = await connect('input.axiom.json', 'output.axiom.json');
  try {
    const names = new Set((await client.listTools()).tools.map(x => x.name));
    for (const name of ['create_board','query_board','open_board','check_source','new_board','query_draft','patch_board','save_as','render_draft']) assert(names.has(name));
    assert.deepEqual(parse(await call(client, 'query_board')), scene);
    const chinese = structuredClone(scene);
    const textObject = chinese.objects.find(object => object.kind === 'text');
    assert(textObject); textObject.content = '中文内容测试 🖌️';
    await writeFile(source, JSON.stringify(chinese));
    assert.deepEqual(parse(await call(client, 'query_board')), chinese);
    await writeFile(source, sourceBytes);
    const opened = parse(await call(client, 'open_board'));
    assert.deepEqual(opened.scene, scene);
    assert.equal(opened.sourceVersion, createHash('sha256').update(sourceBytes).digest('hex'));
    assert(parse(await call(client, 'check_source', {sourceVersion:opened.sourceVersion})).matches);
    const before = scene.objects[0], after = structuredClone(before); after.transform[4] += 1;
    const patched = parse(await call(client, 'patch_board', {revision:opened.revision, changes:[{action:'update',before,after}]}));
    const read = parse(await call(client, 'query_draft')); assert.equal(read.revision, patched.revision);
    const expected = structuredClone(scene); expected.objects[0] = after; assert.deepEqual(read.scene, expected);
    const preview = await call(client, 'render_draft', {bounds:[0,0,320,180],scale:1});
    assert(!preview.isError); const meta = parse(preview); assert.equal(meta.revision, patched.revision);
    assert.equal(typeof meta.runtimeGeneration, 'string'); assert.equal(meta.width,320); assert.equal(meta.height,180);
    const png = Buffer.from(preview.content.find(x=>x.type==='image').data, 'base64');
    assert.equal(png.subarray(0,8).toString('hex'), '89504e470d0a1a0a');
    assert(!(await call(client, 'save_as', {revision:patched.revision})).isError);
    assert.deepEqual(JSON.parse(await readFile(path.join(directory, 'output.axiom.json'))), expected);
    assert((await call(client, 'save_as', {revision:patched.revision})).isError);
    assert.deepEqual(await readFile(source), sourceBytes);
    console.log(JSON.stringify({client:'official MCP SDK', tools:[...names].sort(), fileAndPreview:'pass', overwriteRejected:'pass', sourceUnchanged:'pass', chineseDirectoryAndText:'pass',
      sourceSha256:createHash('sha256').update(sourceBytes).digest('hex'),
      outputSha256:createHash('sha256').update(await readFile(path.join(directory,'output.axiom.json'))).digest('hex'),
      pngSha256:createHash('sha256').update(png).digest('hex')}));
    completed = true;
  } finally { await client.close(); }
} finally {
  if (completed) await rm(directory, {recursive:true,force:true});
  else console.error('Test files retained for readback: '+directory);
}
