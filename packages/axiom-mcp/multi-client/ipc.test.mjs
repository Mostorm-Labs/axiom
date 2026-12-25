import { test } from 'node:test';
import assert from 'node:assert/strict';
import { mkdtemp, chmod, lstat, realpath, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { fileURLToPath } from 'node:url';
import { Client } from '@modelcontextprotocol/sdk/client/index.js';
import { StdioClientTransport } from '@modelcontextprotocol/sdk/client/stdio.js';
import { privateDirectory } from './ipc.mjs';
import { validateGrants } from './owner.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const readToken = 'read-credential-for-isolated-test-only';
const writeToken = 'write-credential-for-isolated-test-only';
const newReadToken = 'new-read-credential-isolated-test-only';
const newWriteToken = 'new-write-credential-isolated-test-only';
const env = (r = readToken, w = writeToken, hold = false) => ({...process.env,TEST_READ_TOKEN:r,TEST_WRITE_TOKEN:w,TEST_HOLD_WRITE:hold?'1':'0'});
async function owner(dir, options = {}) {
  const child = spawn(process.execPath,[path.join(here,'mock-owner.mjs'),dir],{env:env(options.read,options.write,options.hold),stdio:['ignore','pipe','pipe']});
  let errors = ''; child.stderr.on('data', b => errors += b);
  const outcome = await Promise.race([once(child.stdout,'data').then(([b])=>b.toString()),once(child,'exit').then(([code])=>`exit:${code}:${errors}`)]);
  if (outcome !== 'ready\n') throw new Error(outcome);
  return child;
}
async function client(dir, token) {
  const c = new Client({name:'real-stdio-test',version:'1'});
  await c.connect(new StdioClientTransport({command:process.execPath,args:[path.join(here,'stdio.mjs'),dir],env:{...process.env,AXIOM_IPC_TOKEN:token},stderr:'pipe'}));
  return c;
}
const value = result => JSON.parse(result.content[0].text);
async function call(c,name,args = {}) { return c.callTool({name,arguments:args}); }

test('two real stdio clients share one owner; grants, takeover, reauthorization and no replay', {timeout:20000}, async()=>{
  const dir = await realpath(await mkdtemp(path.join(tmpdir(),'axiom-ipc-')));
  let first, second, a, b, fresh;
  try {
    first = await owner(dir,{hold:true});
    assert.equal((await lstat(path.join(dir,'broker.sock'))).mode & 0o777,0o600);
    await assert.rejects(owner(dir),/IPC_OWNER_BUSY/);
    [a,b] = await Promise.all([client(dir,readToken),client(dir,writeToken)]);
    const ta = value(await call(a,'live_targets'))[0], tb = value(await call(b,'live_targets'))[0];
    assert.deepEqual(ta,tb);
    const current = value(await call(a,'live_read',{target:ta}));
    const denied = await call(a,'live_patch',{target:ta,basis:current.basis,changes:[]});
    assert.equal(denied.isError,true); assert.match(denied.content[0].text,/LIVE_ACCESS_DENIED/);
    const foreign = await call(b,'live_read',{target:{...tb,canvasId:'foreign'}});
    assert.equal(foreign.isError,true); assert.match(foreign.content[0].text,/LIVE_TARGET_UNAVAILABLE/);
    const admitted = once(first.stdout,'data');
    const writing = call(b,'live_patch',{target:tb,basis:current.basis,changes:[]});
    assert.equal((await admitted)[0].toString(),'write-admitted\n');
    first.kill('SIGKILL'); await once(first,'exit'); first = undefined;
    const unknown = await writing;
    assert.equal(unknown.isError,true); assert.match(unknown.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await Promise.all([a.close(),b.close()]); a = b = undefined;
    // Retry only owner acquisition while the dead owner's lock helper releases;
    // no MCP request is retried or replayed.
    for (let i=0;i<50;i++) { try { second = await owner(dir,{read:newReadToken,write:newWriteToken}); break; } catch (e) { if (!String(e).includes('IPC_OWNER_BUSY') || i===49) throw e; await new Promise(r=>setTimeout(r,20)); } }
    await assert.rejects(client(dir,writeToken));
    fresh = await client(dir,newWriteToken);
    const next = value(await call(fresh,'live_targets'))[0];
    assert.notEqual(next.connectionId,tb.connectionId);
    const stale = await call(fresh,'live_read',{target:tb}); assert.equal(stale.isError,true);
    const reread = value(await call(fresh,'live_read',{target:next}));
    assert.equal(reread.writes,1);
    assert.equal(value(await call(fresh,'live_read',{target:next})).writes,1);
  } finally {
    await Promise.allSettled([a?.close(),b?.close(),fresh?.close()]);
    for (const p of [first,second]) if (p && p.exitCode === null && p.signalCode === null) { p.kill('SIGTERM'); await once(p,'exit'); }
    await rm(dir,{recursive:true,force:true});
  }
});

test('IPC rejects an accessible directory',async()=>{
  const dir=await mkdtemp(path.join(tmpdir(),'axiom-ipc-mode-'));
  try { await chmod(dir,0o755); await assert.rejects(privateDirectory(dir),/IPC_DIRECTORY_INVALID/); }
  finally { await rm(dir,{recursive:true,force:true}); }
});

test('owner rejects missing, duplicate and malformed grants',()=>{
  const grant={token:readToken,targets:[{sessionId:'s',canvasId:'c',permissions:['read']}]};
  assert.throws(()=>validateGrants([]),/IPC_CONFIG_INVALID/);
  assert.throws(()=>validateGrants([grant,grant]),/IPC_CONFIG_INVALID/);
  assert.throws(()=>validateGrants([{...grant,targets:[{sessionId:'s',canvasId:'c',permissions:['admin']}]}]),/IPC_CONFIG_INVALID/);
  assert.throws(()=>validateGrants([{...grant,token:'short'}]),/IPC_CONFIG_INVALID/);
});
