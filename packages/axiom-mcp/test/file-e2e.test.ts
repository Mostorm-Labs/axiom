import { test } from 'node:test';
import assert from 'node:assert/strict';
import { mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { Client } from '@modelcontextprotocol/sdk/client/index.js';
import { StdioClientTransport } from '@modelcontextprotocol/sdk/client/stdio.js';

test('MCP builds a login scene, rejects stale edits and saves a new file which can be reopened', async () => {
  const dir = await mkdtemp(path.join(tmpdir(), 'axiom-mcp-flow-'));
  const scene = JSON.parse(await readFile(new URL('./assets/login.axiom.json', import.meta.url), 'utf8'));
  const stroke = { id:'40000000000000000000000000000001', kind:'roundStroke', transform:[1,0,0,1,0,0], brush:{size:4,color:[0,0,0,1],opacity:1,roundMode:1,pressureSource:1}, seed:'1', knots:[[10,10,30000],[20,20,40000]] };
  const client = new Client({ name:'file-e2e', version:'1' });
  const transport = new StdioClientTransport({ command:process.execPath, args:['--experimental-strip-types',fileURLToPath(new URL('../dist/server.js',import.meta.url)),'--directory',dir,'--target','source.axiom.json','--output','result.axiom.json'], stderr:'pipe' });
  const call = async (name: string, args: any = {}) => {
    const r: any = await client.callTool({name, arguments:args});
    if (r.isError) throw new Error(r.content[0].text);
    return JSON.parse(r.content[0].text);
  };
  try {
    await client.connect(transport);
    const empty = await call('new_board');
    const created = await call('patch_board', {revision:empty.revision, changes:[...scene.objects, stroke].map(after=>({action:'add',after}))});
    assert.equal(created.results.length,9);
    const duplicate=await call('patch_board',{revision:created.revision,changes:[{action:'add',after:stroke}]});
    assert.equal(duplicate.results[0].status,'alreadyApplied');assert.equal(duplicate.revision,created.revision);
    const label = scene.objects.find((o: any)=>o.kind==='text');
    const queried = await call('query_draft', {id:label.id});
    assert.deepEqual(queried.scene.objects,[label]);
    const changed = {...label, content:'Enter email'};
    await assert.rejects(call('patch_board',{revision:created.revision,changes:[{action:'update',before:label,after:changed},{action:'add',after:{id:'bad'}}]}));
    assert.deepEqual((await call('query_draft',{id:label.id})).scene.objects,[label]);
    const modified = await call('patch_board',{revision:created.revision,changes:[{action:'update',before:label,after:changed},{action:'remove',before:stroke}]});
    await assert.rejects(call('patch_board',{revision:created.revision,changes:[{action:'remove',before:label}]}),/STALE/);
    const saved = await call('save_as',{revision:modified.revision});
    assert.equal(saved.status,'saved');
    assert.deepEqual(JSON.parse(await readFile(path.join(dir,'result.axiom.json'),'utf8')).objects.find((o: any)=>o.id===label.id),changed);
    await assert.rejects(call('save_as',{revision:modified.revision}));
    await writeFile(path.join(dir,'source.axiom.json'),await readFile(path.join(dir,'result.axiom.json')));
    const reopened = await call('open_board');
    assert.deepEqual(reopened.scene.objects.find((o: any)=>o.id===label.id),changed);
    assert.equal(reopened.scene.objects.some((o: any)=>o.id===stroke.id),false);
    assert.equal((await call('check_source',{sourceVersion:reopened.sourceVersion})).matches,true);
    await writeFile(path.join(dir,'source.axiom.json'),'{"version":1,"objects":[]}\n');
    assert.equal((await call('check_source',{sourceVersion:reopened.sourceVersion})).matches,false);
  } finally { await client.close(); await rm(dir,{recursive:true,force:true}); }
});
