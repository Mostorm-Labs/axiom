import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
const root=new URL('../../',import.meta.url);
const result=new URL('verification/fixtures/g5/table-continuity-proof/',root);
test('canonical snapshot shared SnapResolver predicts image bottom attraction before checking pixels',()=>{
 for(const id of ['oldbab6-mixed-d2','current58f-mixed-d2','current58f-table-localize-d2']){
  const r=JSON.parse(fs.readFileSync(new URL(id+'-snap.json',result)));
  assert.deepEqual(r.steps.map(v=>v.effectiveDelta),[[8,4],[40,16],[80,32]]);
  const last=r.steps.at(-1);assert.equal(last.targets.length,1);
  assert.equal(last.y.target,last.targets[0].id);assert.equal(last.y.sourceFeature,1);assert.equal(last.y.targetFeature,2);assert.equal(last.y.correction,2);
  assert.deepEqual(last.targets[0].worldBounds,[1150,750,1230,830]);assert.deepEqual(last.transform,[1,0,0,1,930,782]);
 }
});
