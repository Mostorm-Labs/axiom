// A second client using the official MCP SDK, independent of probe.py.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
import {createHash} from 'node:crypto';
import {inflateSync} from 'node:zlib';

const [sdkDir, fixture, command, ...args] = process.argv.slice(2);
if (!sdkDir || !fixture || !command) throw Error('usage: node sdk-client.mjs <MCP SDK root> <synthetic scene> <server> [args...]');
const {Client} = await import(pathToFileURL(path.join(sdkDir, 'dist/esm/client/index.js')));
const {StdioClientTransport} = await import(pathToFileURL(path.join(sdkDir, 'dist/esm/client/stdio.js')));
const transport = new StdioClientTransport({command, args, stderr:'pipe'});
const client = new Client({name:'c0-official-sdk-client', version:'1'});
const parse = result => JSON.parse(result.content[0].text);
const call = (name, args={}) => client.callTool({name, arguments:args});
try {
  await client.connect(transport);
  const names = new Set((await client.listTools()).tools.map(x => x.name));
  for (const name of ['new_board','patch_board','query_draft']) assert(names.has(name));
  const fullFixture = process.env.AXIOM_C0_FULL_FIXTURE;
  const scene = JSON.parse(await readFile(fullFixture || fixture, 'utf8'));
  const objects = fullFixture ? scene.objects : [scene.objects[0]];
  if (fullFixture) {
    assert.equal(objects.length,325);
    assert.equal(objects.filter(x => x.kind === 'shape').length,309);
    assert.equal(objects.filter(x => x.kind === 'roundStroke').length,16);
    assert(names.has('render_draft'));
  }
  const obj = objects[0];
  const created = await call('new_board'); assert(!created.isError);
  const initial = parse(created).revision;
  const patched = await call('patch_board', {revision:initial, changes:objects.map(after=>({action:'add',after}))});
  assert(!patched.isError);
  const revision = parse(patched).revision;
  assert.notEqual(revision, initial);
  assert((await call('patch_board', {revision:initial, changes:[]})).isError);
  const read = await call('query_draft'); assert(!read.isError);
  assert.deepEqual(parse(read).scene, {version:1,objects});
  assert.equal(parse(read).revision, revision);
  const idem = await call('patch_board', {revision, changes:[{action:'add',after:obj}]});
  assert(!idem.isError); assert.equal(parse(idem).revision, revision);
  assert.equal(parse(idem).results[0].status, 'alreadyApplied');
  let preview;
  if (fullFixture) {
    const render = async expectedRevision => {
      const result = await call('render_draft',{bounds:[-100,-100,1200,1200],scale:1});
      assert(!result.isError); const meta = parse(result);
      assert.equal(meta.revision, expectedRevision); assert.equal(meta.mimeType,'image/png');
      assert.equal(meta.width,1300); assert.equal(meta.height,1300);
      const item = result.content.find(x => x.type === 'image'); assert.equal(item.mimeType,'image/png');
      const bytes = Buffer.from(item.data,'base64'); assert.equal(bytes.subarray(0,8).toString('hex'),'89504e470d0a1a0a');
      assert.equal(bytes.readUInt32BE(16),1300); assert.equal(bytes.readUInt32BE(20),1300);
      const chunks=[]; for(let p=8;p<bytes.length;) {const n=bytes.readUInt32BE(p); const typ=bytes.toString('ascii',p+4,p+8); if(typ==='IDAT') chunks.push(bytes.subarray(p+8,p+8+n)); p+=12+n; if(typ==='IEND') {assert.equal(p,bytes.length); break;}}
      assert(inflateSync(Buffer.concat(chunks)).length > 1300*1300);
      return createHash('sha256').update(bytes).digest('hex');
    };
    const before = await render(revision);
    const after = structuredClone(obj); after.transform[4] += 1;
    const changed = await call('patch_board',{revision,changes:[{action:'update',before:obj,after}]});
    assert(!changed.isError); const next = parse(changed).revision;
    const verified = parse(await call('query_draft'));
    assert.deepEqual(verified.scene.objects, [after,...objects.slice(1)]); assert.equal(verified.revision,next);
    const afterImage = await render(next); assert.notEqual(before,afterImage);
    preview = {beforeSha256:before,afterSha256:afterImage};
  }
  console.log(JSON.stringify({client:'official MCP SDK',names:[...names].sort(),staleRecovery:'pass',idempotence:'pass',preview}));
} finally { await client.close(); }
