import {test} from 'node:test';
import assert from 'node:assert/strict';
import {planFlow,planConstraints,applyPlan} from '../../tools/axiom-cli/layout/index.mjs';

const section='10000000000000000000000000000000',a='20000000000000000000000000000000',b='30000000000000000000000000000000';
const children=[{id:a,rect:[3,4,20,10]},{id:b,rect:[8,9,30,20]}];
test('horizontal, vertical, alignment, padding and distribution',()=>{
  const horizontal=planFlow({frame:[10,20,100,80],children,padding:[5,10,15,10],gap:7,align:'center'});
  assert.deepEqual(horizontal.map(p=>p.after),[[20,50,20,10],[47,45,30,20]]);
  const vertical=planFlow({frame:[10,20,100,80],children,direction:'vertical',padding:[5,10,15,10],gap:2,align:'end',distribution:'space-between'});
  assert.deepEqual(vertical.map(p=>p.after),[[80,25,20,10],[70,65,30,20]]);
  assert.ok(planFlow({frame:[10,20,100,80],children:horizontal.map(p=>({id:p.id,rect:p.after})),padding:[5,10,15,10],gap:7,align:'center'}).every(p=>p.matrix[4]===0&&p.matrix[5]===0));
});
test('fixed-size constraints preserve start, center or end offset after frame move and resize',()=>{
  const args={beforeFrame:[10,20,100,80],afterFrame:[20,15,140,100],children};
  assert.deepEqual(planConstraints({...args,horizontal:'end',vertical:'center'}).map(p=>p.after),[[53,9,20,10],[58,14,30,20]]);
  assert.deepEqual(planConstraints(args).map(p=>p.after),[[13,-1,20,10],[18,4,30,20]]);
  assert.deepEqual(planConstraints({...args,children:[{...children[0],horizontal:'end'},children[1]]}).map(p=>p.after),[[53,-1,20,10],[18,4,30,20]]);
});
test('invalid, duplicate and overflowing input rejects',()=>{
  for (const args of [
    {frame:[0,0,0,10],children}, {frame:[0,0,100,100],children:[children[0],children[0]]},
    {frame:[0,0,100,100],children,gap:NaN}, {frame:[0,0,10,10],children},
    {frame:[0,0,100,100],children,padding:[0,0,-1,0]},
  ]) assert.throws(()=>planFlow(args));
});
test('adapter validates hierarchy and generation, applies prefix with fresh generation and reports failures',async()=>{
  let generation='1';const calls=[];
  const basis=()=>({owner:a,documentId:b,target:{runtimeEpoch:'1',viewId:'1',viewEpoch:'1',attachmentEpoch:'1'},generation});
  const controller={
    readSceneBasis:async()=>basis(),readSection:async()=>({available:true,objectId:section,children:[a,b],generation}),
    queryObjects:async()=>({generation,objects:children.map(({id,rect:[x,y,w,h]})=>({objectId:id,bounds:[x,y,x+w,y+h]}))}),
    transformObjects:async request=>{calls.push(request);generation=String(+generation+1);return {changed:true};},
  };
  const plan=planFlow({frame:[0,0,100,100],children,gap:3});
  const saved=basis();const result=await applyPlan(controller,{sectionId:section,basis:saved,plan});
  assert.deepEqual(calls.map(c=>c.generation),['1','2']);assert.equal(result.generation,'3');
  await assert.rejects(applyPlan(controller,{sectionId:section,basis:saved,plan}),/STALE/);
  await assert.rejects(applyPlan(controller,{sectionId:section,basis:{...basis(),owner:section},plan}),/STALE/);
  generation='1';controller.readSection=async()=>({available:true,objectId:section,children:[a],generation});
  await assert.rejects(applyPlan(controller,{sectionId:section,basis:basis(),plan}),/HIERARCHY_MISMATCH/);
  controller.readSection=async()=>({available:true,objectId:section,children:[a,b],generation});
  controller.transformObjects=async()=>{throw Error('unknown');};
  await assert.rejects(applyPlan(controller,{sectionId:section,basis:basis(),plan}),e=>e.message==='LAYOUT_APPLY_INCOMPLETE'&&e.failedId===a&&e.receipts.length===0);
  controller.transformObjects=async()=>{if(generation==='2')throw Error('unknown');generation='2';return {changed:true};};
  await assert.rejects(applyPlan(controller,{sectionId:section,basis:basis(),plan}),e=>e.message==='LAYOUT_APPLY_INCOMPLETE'&&e.failedId===b&&e.receipts.length===1);
});
