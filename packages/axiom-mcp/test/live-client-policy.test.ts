import {test} from 'node:test';
import assert from 'node:assert/strict';
import {registerLiveRpcTools} from '../dist/index.js';

const a={sessionId:'s',canvasId:'a',connectionId:'ca'};
const b={sessionId:'s',canvasId:'b',connectionId:'cb'};
const c={sessionId:'hidden',canvasId:'c',connectionId:'cc'};
function setup(policy:any) {
  const handlers:any={}, calls:any[]=[];
  const server:any={registerTool:(name:string,_schema:any,handler:any)=>{handlers[name]=handler;}};
  const rpc:any={targets:()=>[a,b,c],sessions:()=>[{sessionId:'s',canvases:[{target:a},{target:b}]},{sessionId:'hidden',canvases:[{target:c}]}],
    select:(t:any)=>{if(![a,b,c].some(x=>JSON.stringify(x)===JSON.stringify(t)))throw Error('LIVE_TARGET_INVALID');return {...t};},
    revoke:(t:any)=>calls.push(['revoke',t]),call:async(t:any,m:string)=>{calls.push([m,t]);return {};}};
  registerLiveRpcTools(server,rpc,policy);
  return {handlers,calls};
}
const content=(result:any)=>JSON.parse(result.content[0].text);

test('client policy filters discovery and gates each complete target and operation',async()=>{
  const {handlers,calls}=setup({allow:(target:any, permission:string)=>target.canvasId==='a' && permission==='read' || target.canvasId==='b' && permission==='write'});
  assert.deepEqual(content(await handlers.live_targets({})),[a]);
  assert.deepEqual(content(await handlers.live_sessions({})),[{sessionId:'s',canvases:[{target:a}]}]);
  assert.deepEqual(content(await handlers.live_select({target:a})),a);
  for(const [name,args] of [
    ['live_select',{target:b}],['live_read',{target:b}],['live_screenshot',{target:b}],
    ['live_import',{target:a,basis:{},scene:{}}],['live_patch',{target:a,basis:{},changes:[]}],
    ['live_patch_atomic',{target:a,basis:{},changes:[]}],['live_revoke',{target:a}],
    ['live_read',{target:{...a,connectionId:'stale'}}],['live_read',{target:c}],
  ] as const) await assert.rejects(handlers[name](args),/LIVE_TARGET_UNAVAILABLE/);
  assert.equal(calls.length,0);
  await handlers.live_read({target:a});await handlers.live_patch({target:b,basis:{},changes:[]});
  assert.deepEqual(calls.map(x=>x[0]),['scene.read','scene.patch']);
});

test('missing, non-boolean and throwing policies deny without dispatch',async()=>{
  for(const policy of [undefined,{}, {allow:()=>1},{allow:()=>{throw Error('secret');}}]) {
    const {handlers,calls}=setup(policy);
    assert.deepEqual(content(await handlers.live_targets({})),[]);
    assert.deepEqual(content(await handlers.live_sessions({})),[]);
    await assert.rejects(handlers.live_read({target:a}),/^Error: LIVE_TARGET_UNAVAILABLE$/);
    await assert.rejects(handlers.live_revoke({target:a}),/^Error: LIVE_TARGET_UNAVAILABLE$/);
    assert.equal(calls.length,0);
  }
});
