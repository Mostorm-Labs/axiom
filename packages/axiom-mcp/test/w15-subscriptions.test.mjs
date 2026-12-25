import test from 'node:test';
import assert from 'node:assert/strict';
import {registerLiveRpcTools} from '../dist/live-stdio.js';

const target={sessionId:'same',canvasId:'same',connectionId:'one'};
const id=n=>String(n).repeat(32);
const value=result=>JSON.parse(result.content[0].text);
const state=(revision,roots=[])=>({generation:'1',selectionRevision:String(revision),roots,primary:roots[0]??null,groupScope:null});
function make() {
  const handlers=new Map();let allowed=true,current=state(1);
  const rpc={select:t=>{if(!allowed || t.connectionId!==target.connectionId)throw Error('gone');return t;},
    call:async(_t,method)=>{assert.equal(method,'document.selection');return structuredClone(current);},targets:()=>[target],sessions:()=>[]};
  registerLiveRpcTools({registerTool:(name,_schema,fn)=>handlers.set(name,fn)},rpc,{allow:()=>allowed});
  return {call:(name,args)=>handlers.get(name)(args),set:s=>{current=s;},revoke:()=>{allowed=false;}};
}
test('selection polling is bounded, ordered and reports gaps without replay',async()=>{
  const a=make(),b=make();
  const first=value(await a.call('live_selection_subscribe',{target}));assert.equal(first.type,'snapshot');
  await assert.rejects(b.call('live_selection_poll',{subscription:first.subscription}),/LIVE_SUBSCRIPTION_UNAVAILABLE/);
  assert.equal(value(await a.call('live_selection_poll',{subscription:first.subscription})).type,'unchanged');
  a.set(state(2,[id(1)]));let event=value(await a.call('live_selection_poll',{subscription:first.subscription}));
  assert.deepEqual([event.type,event.from,event.added,event.removed],['delta','1',[id(1)],[]]);
  a.set(state(5,[id(2)]));event=value(await a.call('live_selection_poll',{subscription:first.subscription}));
  assert.equal(event.type,'resync');assert.equal(event.reason,'gap');assert.deepEqual(event.state.roots,[id(2)]);
  const tokens=[];for(let i=0;i<15;i++)tokens.push(value(await a.call('live_selection_subscribe',{target})).subscription);
  await assert.rejects(a.call('live_selection_subscribe',{target}),/LIVE_LIMIT_EXCEEDED/);
  assert.equal(value(await a.call('live_selection_unsubscribe',{subscription:tokens[0]})).unsubscribed,true);
  await a.call('live_selection_subscribe',{target});
  a.revoke();await assert.rejects(a.call('live_selection_poll',{subscription:first.subscription}),/LIVE_TARGET_UNAVAILABLE/);
  await assert.rejects(a.call('live_selection_poll',{subscription:first.subscription}),/LIVE_SUBSCRIPTION_UNAVAILABLE/);
});

test('selection tokens reject malformed Agent values without retaining them',async()=>{
  const a=make();a.set({generation:'1',selectionRevision:'18446744073709551616',roots:[],primary:null,groupScope:null});
  await assert.rejects(a.call('live_selection_subscribe',{target}),/LIVE_AGENT_ERROR/);
  a.set(state(1));const watch=value(await a.call('live_selection_subscribe',{target}));
  a.set({generation:'1',selectionRevision:'2',roots:[id(1),id(1)],primary:id(1),groupScope:null});
  await assert.rejects(a.call('live_selection_poll',{subscription:watch.subscription}),/LIVE_AGENT_ERROR/);
  await assert.rejects(a.call('live_selection_poll',{subscription:watch.subscription}),/LIVE_SUBSCRIPTION_UNAVAILABLE/);
});

test('a new authorization epoch invalidates an old token on the same route',async()=>{
  const a=make();a.set({...state(1),scopeEpoch:'4'});
  const watch=value(await a.call('live_selection_subscribe',{target}));assert.equal(watch.state.scopeEpoch,undefined);
  a.set({...state(2,[id(1)]),scopeEpoch:'6'});
  await assert.rejects(a.call('live_selection_poll',{subscription:watch.subscription}),/LIVE_SUBSCRIPTION_UNAVAILABLE/);
  const fresh=value(await a.call('live_selection_subscribe',{target}));assert.deepEqual(fresh.state.roots,[id(1)]);
});
