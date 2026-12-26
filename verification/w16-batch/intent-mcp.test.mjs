import test from 'node:test';
import assert from 'node:assert/strict';
import {registerLiveRpcTools} from '../../packages/axiom-mcp/dist/live-stdio.js';

const target={sessionId:'session',canvasId:'canvas',connectionId:'connection'};
const groupId='1'.repeat(32),batchId='2'.repeat(32),basis={generation:'1'};
const decode=result=>JSON.parse(result.content[0].text);
function fixture(){
  const groups=new Map(),dispatch=[];let epoch='7',lose=false;
  const rpc={select:t=>t,targets:()=>[target],sessions:()=>[],call:async(_target,method,args)=>{
    if(method==='document.selection')return {generation:'1',selectionRevision:'1',roots:[],primary:null,groupScope:null,scopeEpoch:epoch};
    dispatch.push({method,args});
    if(method==='document.intentBegin'){groups.set(args.groupId,[]);return {ok:true};}
    if(method==='document.intentTransform'){
      groups.get(args.groupId).push(args.batchId);
      if(lose){lose=false;throw Error('LIVE_WRITE_OUTCOME_UNKNOWN');}
      return {ok:true,changed:false};
    }
    if(method==='document.intentRead')return {closed:false,historyApplied:true,batches:groups.get(args.groupId).map(id=>({batchId:id,commits:[]}))};
    throw Error(`unexpected ${method}`);
  }};
  const client=()=>{const handlers=new Map();registerLiveRpcTools({registerTool:(name,_schema,fn)=>handlers.set(name,fn)},rpc,{allow:()=>true});return (name,args)=>handlers.get(name)(args);};
  return {client,dispatch,setEpoch:value=>epoch=value,loseResponse:()=>lose=true};
}

test('MCP groups are client scoped; unknown results are read without dispatching again',async()=>{
  const f=fixture(),a=f.client(),b=f.client();
  await a('live_intent_begin',{target,basis,groupId});
  await assert.rejects(b('live_intent_read',{target,basis,groupId}),/LIVE_TARGET_UNAVAILABLE/);
  await b('live_intent_begin',{target,basis,groupId});
  const begins=f.dispatch.filter(x=>x.method==='document.intentBegin');
  assert.notEqual(begins[0].args.groupId,groupId);assert.notEqual(begins[0].args.groupId,begins[1].args.groupId);
  await assert.rejects(a('live_intent_begin',{target,basis,groupId}),/LIVE_LIMIT_EXCEEDED/);
  f.loseResponse();await assert.rejects(a('live_intent_transform',{target,basis,groupId,batchId,transform:{objectIds:['3'.repeat(32)],matrix:[1,0,0,1,1,0]}}),/LIVE_WRITE_OUTCOME_UNKNOWN/);
  const status=decode(await a('live_intent_read',{target,basis,groupId}));assert.deepEqual(status.batches,[{batchId,commits:[]}]);
  assert.equal(f.dispatch.filter(x=>x.method==='document.intentTransform').length,1);
  assert.deepEqual(decode(await b('live_intent_read',{target,basis,groupId})).batches,[]);
  f.setEpoch('8');await assert.rejects(a('live_intent_read',{target,basis,groupId}),/LIVE_TARGET_UNAVAILABLE/);
  f.setEpoch('7');await assert.rejects(a('live_intent_read',{target,basis,groupId}),/LIVE_TARGET_UNAVAILABLE/);
});
