import {test} from 'node:test';
import assert from 'node:assert/strict';
import {runDrawingScript} from '../../packages/axiom-drawing-sandbox/index.mjs';
import {exampleScript,exampleParams,createFlowAdapter} from '../../packages/axiom-drawing-sandbox/example.mjs';

const target={sessionId:'s',canvasId:'a',connectionId:'c'};
const script=steps=>JSON.stringify({version:1,steps});
const mock=fn=>{const calls=[];return {calls,execute:async req=>{calls.push(req);return fn(req,calls.length);}};};

test('parameter expansion uses host command path, fresh basis and preview',async()=>{
  const c=mock(r=>r.command==='live_read'?{basis:{opaque:1},scene:{objects:[]}}:r.command==='live_patch'?{status:'applied'}:{mimeType:'image/png'});
  const r=await runDrawingScript({client:c,target,script:exampleScript,params:exampleParams});
  assert.equal(r.status,'complete');assert.deepEqual(c.calls.map(x=>x.command),['live_read','live_patch','live_read','live_screenshot']);
  assert.deepEqual(c.calls[1].basis,{opaque:1});assert.equal(c.calls[1].changes.length,2);
});

test('W7 adapter maps only planned direct IDs and world translations',async()=>{
  const shape={id:'10000000000000000000000000000001',kind:'shape',transform:[1,0,0,1,10,20]};
  const request={frame:[0,0,100,100],children:[{id:shape.id,rect:[10,20,10,10]}],direction:'horizontal'};
  const adapter=createFlowAdapter(()=>[{id:shape.id,matrix:[1,0,0,1,5,-3]}],[shape]);
  const c=mock(r=>r.command==='live_read'?{basis:{x:1}}:{status:'applied'});
  const result=await runDrawingScript({client:c,target,script:script([{op:'read'},{op:'layout',request}]),layoutAdapter:adapter});
  assert.equal(result.status,'complete');assert.deepEqual(c.calls[1].changes[0].after.transform,[1,0,0,1,15,17]);
  const bad=createFlowAdapter(()=>[{id:'foreign',matrix:[1,0,0,1,1,1]}],[shape]);
  const rejected=await runDrawingScript({client:c,target,script:script([{op:'read'},{op:'layout',request}]),layoutAdapter:bad});assert.equal(rejected.error,'INVALID_LAYOUT_PLAN');
});
test('reject invalid instructions, parameter and limits before dispatch',async()=>{
  const c=mock(()=>({}));
  for(const s of [script([{op:'read'},{op:'shell',command:'echo bad'}]),script([{op:'patch',changes:{$param:'missing'}}]),script(Array(65).fill({op:'read'})),script([{op:'patch',changes:Array(513).fill({})}])])
    await assert.rejects(runDrawingScript({client:c,target,script:s}),/INVALID_STEP|INVALID_PARAMETER|INVALID_SCRIPT|INPUT_LIMIT/);
  await assert.rejects(runDrawingScript({client:c,target,script:'{"version":1,"steps":[],"__proto__":{}}'}),/INVALID_KEY/);
  const many=Array(100).fill({$param:'big'});await assert.rejects(runDrawingScript({client:c,target,script:script([{op:'patch',changes:many}]),params:JSON.stringify({big:'x'.repeat(10000)})}),/INPUT_LIMIT/);
  assert.equal(c.calls.length,0);
});
test('no automatic replay after partial or unknown and write consumes basis',async()=>{
  for(const unknown of [false,true]) {
    const c=mock(r=>{if(r.command==='live_read')return {basis:{token:'x'}};if(unknown)throw Object.assign(Error('lost'),{code:'LIVE_WRITE_OUTCOME_UNKNOWN'});return {status:'failed',results:[{status:'applied'}],remainingFrom:2,failed:{outcome:'unknown'}};});
    const r=await runDrawingScript({client:c,target,script:script([{op:'read'},{op:'patch',changes:[{},{}]},{op:'read'},{op:'patch',changes:[]}])});
    assert.equal(r.status,'stopped');assert.equal(r.step,1);assert.equal(c.calls.length,2);
  }
  const c=mock(r=>r.command==='live_read'?{basis:{x:1}}:{status:'applied'});
  const r=await runDrawingScript({client:c,target,script:script([{op:'read'},{op:'patch',changes:[]},{op:'patch',changes:[]}])});
  assert.equal(r.error,'READ_REQUIRED');assert.equal(c.calls.length,2);
});
test('host permissions apply to each dispatch, including changed grants',async()=>{
  let write=false;const c=mock(r=>{if(r.command==='live_patch'&&!write)throw Error('LIVE_ACCESS_DENIED');return {basis:{x:1}};});
  let r=await runDrawingScript({client:c,target,script:script([{op:'read'},{op:'patch',changes:[]},{op:'preview'}])});
  assert.equal(r.error,'LIVE_ACCESS_DENIED');assert.equal(c.calls.length,2);
  write=true;r=await runDrawingScript({client:c,target,script:script([{op:'read'},{op:'patch',changes:[]}])});assert.equal(r.status,'complete');
});
test('trusted layout adapter receives only resolved JSON and its output is bounded',async()=>{
  const c=mock(r=>r.command==='live_read'?{basis:{x:1}}:{status:'applied'});let seen;
  const s=script([{op:'read'},{op:'layout',request:{$param:'request'}}]);
  const r=await runDrawingScript({client:c,target,script:s,params:JSON.stringify({request:{kind:'frame'}}),layoutAdapter:async input=>{seen=JSON.parse(input);return '[]';}});
  assert.equal(r.status,'complete');assert.deepEqual(seen,{kind:'frame'});assert.equal(c.calls[1].command,'live_patch');
  const x=await runDrawingScript({client:c,target,script:s,params:JSON.stringify({request:{}}),layoutAdapter:async()=>JSON.stringify(Array(513).fill({}))});assert.equal(x.error,'INPUT_LIMIT');
  const before={id:'a',kind:'shape',transform:[1,0,0,1,0,0]};
  for(const changes of [[{action:'add',after:before}],[{action:'update',before,after:{...before,kind:'text'}}],[{action:'update',before,after:{...before,transform:[2,0,0,1,0,0]}}]]) {
    const invalid=await runDrawingScript({client:c,target,script:s,params:'{"request":{}}',layoutAdapter:async()=>JSON.stringify(changes)});
    assert.equal(invalid.error,'INVALID_LAYOUT_RESULT');
  }
});
