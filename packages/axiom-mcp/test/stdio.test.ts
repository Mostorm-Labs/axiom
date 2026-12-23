import { test } from 'node:test';
import assert from 'node:assert/strict';
import { mkdtemp, mkdir, readFile, rename, rm, symlink, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { Client } from '@modelcontextprotocol/sdk/client/index.js';
import { StdioClientTransport } from '@modelcontextprotocol/sdk/client/stdio.js';

const server = fileURLToPath(new URL('../dist/server.js', import.meta.url));
test('real MCP stdio client creates once, reads and rejects symlinks', async () => {
  const dir = await mkdtemp(path.join(tmpdir(), 'axiom-mcp-test-'));
  const target = path.join(dir, 'board.axiom.json');
  const client = new Client({ name: 'acceptance-client', version: '1' });
  const transport = new StdioClientTransport({ command: process.execPath, args: ['--experimental-strip-types', server, '--directory', dir, '--target', 'board.axiom.json'], stderr: 'pipe' });
  try {
    await client.connect(transport);
    assert.deepEqual((await client.listTools()).tools.map(t => t.name).sort(), ['check_source','create_board','new_board','open_board','patch_board','query_board','query_draft','save_as']);
    assert.notEqual((await client.callTool({ name: 'create_board', arguments: {} })).isError, true);
    const bytes = await readFile(target, 'utf8');
    assert.deepEqual(JSON.parse(bytes), { version: 1, objects: [] });
    assert.equal((await client.callTool({ name: 'create_board', arguments: {} })).isError, true);
    assert.equal(await readFile(target, 'utf8'), bytes);
    const result: any = await client.callTool({ name: 'query_board', arguments: {} });
    assert.deepEqual(JSON.parse(result.content[0].text), { version: 1, objects: [] });
    await rm(target);
    const outside = path.join(dir, 'outside');
    await writeFile(outside, 'do not change');
    await symlink(outside, target);
    assert.equal((await client.callTool({ name: 'query_board', arguments: {} })).isError, true);
    assert.equal((await client.callTool({ name: 'create_board', arguments: {} })).isError, true);
    assert.equal(await readFile(outside, 'utf8'), 'do not change');
  } finally { await client.close(); await rm(dir, { recursive: true, force: true }); }
});

test('replacing the granted directory does not redirect a file operation', async () => {
  const parent=await mkdtemp(path.join(tmpdir(),'axiom-mcp-dir-'));
  const dir=path.join(parent,'granted'), moved=path.join(parent,'moved'), outside=path.join(parent,'outside');
  await mkdir(dir);await mkdir(outside);
  const client=new Client({name:'directory-race',version:'1'});
  try {
    await client.connect(new StdioClientTransport({command:process.execPath,args:['--experimental-strip-types',server,'--directory',dir,'--target','board.axiom.json'],stderr:'pipe'}));
    await rename(dir,moved);await symlink(outside,dir);
    assert.equal((await client.callTool({name:'create_board',arguments:{}})).isError,true);
    await assert.rejects(readFile(path.join(outside,'board.axiom.json')));
    await assert.rejects(readFile(path.join(moved,'board.axiom.json')));
  } finally {await client.close();await rm(parent,{recursive:true,force:true});}
});
