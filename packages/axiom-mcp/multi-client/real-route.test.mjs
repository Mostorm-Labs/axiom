import { test } from 'node:test';
import assert from 'node:assert/strict';
import { cp, mkdir, mkdtemp, readFile, realpath, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { fileURLToPath, pathToFileURL } from 'node:url';
import ts from 'typescript';
import WebSocket from 'ws';
import { Client } from '@modelcontextprotocol/sdk/client/index.js';
import { StdioClientTransport } from '@modelcontextprotocol/sdk/client/stdio.js';

const here = path.dirname(fileURLToPath(import.meta.url));
const r = 'read-test-token-at-least-32-bytes-long';
const w = 'write-test-token-at-least-32-bytes-long';
const agentToken = 'agent-test-token-at-least-32-bytes-long';
const origin = 'http://localhost:5173';
async function owner(dir, module, read, write, formalDir) {
  const grants=[{token:read,targets:[{sessionId:'session',canvasId:'canvas',permissions:['read']}]},{token:write,targets:[{sessionId:'session',canvasId:'canvas',permissions:['read','write']}]}];
  const args=formalDir?[path.join(formalDir,'multi-client/owner-cli.mjs'),dir,'0',origin]:[path.join(here,'rpc-owner.mjs'),dir];
  const p = spawn(process.execPath,args,{env:{...process.env,TEST_RPC_MODULE:module,TEST_AGENT_TOKEN:agentToken,TEST_READ_TOKEN:read,TEST_WRITE_TOKEN:write,AXIOM_LIVE_TOKEN:agentToken,AXIOM_SHARED_GRANTS:JSON.stringify(grants)},stdio:['ignore','pipe','pipe']});
  let errors=''; p.stderr.on('data', b=>errors+=b);
  const stream=formalDir?p.stderr:p.stdout;
  const exited=once(p,'exit');
  const output = await Promise.race([once(stream,'data').then(([b])=>b.toString()),exited.then(([c])=>`exit:${c}:${errors}`)]);
  const match=output.match(formalDir?/^Axiom shared Live RPC listening on 127\.0\.0\.1:(\d+)\n$/:/^ready:(\d+)\n$/);
  if (!match) { await exited; throw new Error(output+errors); }
  return {p,port:Number(match[1])};
}
async function client(dir,token) {
  const c=new Client({name:'actual-stdio-client',version:'1'});
  await c.connect(new StdioClientTransport({command:process.execPath,args:[path.join(here,'stdio.mjs'),dir],env:{...process.env,AXIOM_IPC_TOKEN:token},stderr:'pipe'}));
  return c;
}
async function agent(port,onRequest,canvasId='canvas') {
  const ws = new WebSocket(`ws://127.0.0.1:${port}/`,{origin});
  await once(ws,'open'); const registered=once(ws,'message');
  ws.send(JSON.stringify({jsonrpc:'2.0',id:'registration',method:'session.register',params:{protocol:'axiom-live/1',token:agentToken,sessionId:'session',canvasId,generation:'1',capabilities:['scene.read','scene.patch']}}));
  const [data] = await registered; const result = JSON.parse(data.toString()).result;
  assert.ok(result?.connectionId); ws.on('message',b=>onRequest(ws,JSON.parse(b.toString())));
  return {ws,target:{sessionId:'session',canvasId,connectionId:result.connectionId}};
}
const call = (c,name,args={}) => c.callTool({name,arguments:args});
const val = res => JSON.parse(res.content[0].text);

test('real P0 or 49 owner with two stdio clients and a loopback Agent, including takeover', {timeout:20000}, async()=>{
  const dir=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-route-')));
  const build=await mkdtemp(path.join(here,'../.test-route-'));
  const source=process.env.AXIOM_P1_RPC_SOURCE || path.join(here,'../src/live-rpc.ts');
  const emitted=ts.transpileModule(await readFile(source,'utf8'),{compilerOptions:{target:ts.ScriptTarget.ES2022,module:ts.ModuleKind.ES2022}}).outputText;
  const modulePath=path.join(build,'route.mjs'); await writeFile(modulePath,emitted);
  let formalDir;
  if (process.env.AXIOM_P1_TOOLS_SOURCE) {
    formalDir=build; await mkdir(path.join(build,'dist'));
    await cp(here,path.join(build,'multi-client'),{recursive:true});
    await writeFile(path.join(build,'dist/live-rpc.js'),emitted);
    const toolsSource=await readFile(process.env.AXIOM_P1_TOOLS_SOURCE,'utf8');
    await writeFile(path.join(build,'dist/live-stdio.js'),ts.transpileModule(toolsSource,{compilerOptions:{target:ts.ScriptTarget.ES2022,module:ts.ModuleKind.ES2022}}).outputText);
    const routePackage=path.join(build,'node_modules/@mostorm/axiom-mcp');
    await mkdir(routePackage,{recursive:true});
    await writeFile(path.join(routePackage,'package.json'),JSON.stringify({name:'@mostorm/axiom-mcp',type:'module',exports:'./index.js'}));
    await writeFile(path.join(routePackage,'index.js'),"export {LiveRpcServer} from '../../../dist/live-rpc.js'; export {registerLiveRpcTools} from '../../../dist/live-stdio.js';\n");
  }
  let first,second,a,b,c,one,two,other,writeCount=0,notifyWrite;
  const basis={owner:'isolated-test',generation:'42'};
  const respond=(ws,msg)=>{
    if(msg.method==='scene.read') ws.send(JSON.stringify({jsonrpc:'2.0',id:msg.id,result:{basis,scene:{version:1,objects:[]}}}));
    if(msg.method==='scene.patch') { writeCount++; notifyWrite(); }
  };
  try {
    first=await owner(dir,pathToFileURL(modulePath).href,r,w,formalDir);
    await assert.rejects(owner(dir,pathToFileURL(modulePath).href,r,w,formalDir),/IPC_OWNER_BUSY/);
    one=await agent(first.port,respond);
    other=await agent(first.port,respond,'foreign');
    [a,b]=await Promise.all([client(dir,r),client(dir,w)]);
    assert.deepEqual(val(await call(a,'live_targets')),[one.target]);
    assert.deepEqual(val(await call(b,'live_targets')),[one.target]);
    if (process.env.AXIOM_P1_EXPECT_SESSIONS === '1') {
      assert.deepEqual(val(await call(a,'live_select',{target:one.target})),one.target);
      assert.equal(val(await call(b,'live_sessions'))[0].canvases[0].target.connectionId,one.target.connectionId);
      assert.equal(val(await call(b,'live_sessions'))[0].canvases.length,1);
      const hidden=await call(b,'live_select',{target:other.target}); assert.equal(hidden.isError,true);
    }
    const read=val(await call(a,'live_read',{target:one.target}));
    const denied=await call(a,'live_patch',{target:one.target,basis:read.basis,changes:[]});
    assert.equal(denied.isError,true); assert.match(denied.content[0].text,/LIVE_TARGET_UNAVAILABLE/); assert.equal(writeCount,0);
    const foreign=await call(b,'live_read',{target:other.target}); assert.equal(foreign.isError,true);
    if (formalDir) { const revoke=await call(b,'live_revoke',{target:one.target}); assert.equal(revoke.isError,true); assert.match(revoke.content[0].text,/LIVE_TARGET_UNAVAILABLE/); }
    const sent=new Promise(resolve=>notifyWrite=resolve);
    const pending=call(b,'live_patch',{target:one.target,basis:read.basis,changes:[]});
    await sent; first.p.kill('SIGKILL'); await once(first.p,'exit'); first=undefined;
    const unknown=await pending; assert.equal(unknown.isError,true); assert.match(unknown.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await Promise.all([a.close(),b.close()]); a=b=undefined;
    for(let i=0;i<50;i++) { try { second=await owner(dir,pathToFileURL(modulePath).href,r+'-new',w+'-new',formalDir); break; } catch(e) { if(!String(e).includes('IPC_OWNER_BUSY')||i===49) throw e; await new Promise(resolve=>setTimeout(resolve,20)); } }
    await assert.rejects(client(dir,w));
    two=await agent(second.port,respond); c=await client(dir,w+'-new');
    assert.notEqual(two.target.connectionId,one.target.connectionId);
    const stale=await call(c,'live_read',{target:one.target}); assert.equal(stale.isError,true);
    assert.deepEqual(val(await call(c,'live_read',{target:two.target})).basis,basis);
    assert.equal(writeCount,1);
  } finally {
    await Promise.allSettled([a?.close(),b?.close(),c?.close()]);
    one?.ws.terminate(); two?.ws.terminate(); other?.ws.terminate();
    for(const x of [first,second]) if(x && x.p.exitCode===null && x.p.signalCode===null) { x.p.kill('SIGTERM'); await once(x.p,'exit'); }
    await rm(dir,{recursive:true,force:true}); await rm(build,{recursive:true,force:true});
  }
});
