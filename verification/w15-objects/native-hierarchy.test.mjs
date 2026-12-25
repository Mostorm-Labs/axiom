import test from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {createHeadlessController} from '../../sdk/native/node/controller.mjs';

const sdk=process.env.AXIOM_W15_NATIVE_SDK;
test('native canonical hierarchy locates and edits one nested object', {skip:!sdk && 'set AXIOM_W15_NATIVE_SDK'}, async()=>{
  const controller=await createHeadlessController({library:path.join(sdk,'lib/axiom.framework/axiom'),
    options:{documentId:'1234567890abcdef1234567890abcdef',permission:'localSingleUser'}});
  try {
    const a=await controller.createShape({kind:'rectangle',bounds:{x:10,y:20,width:30,height:40}});
    const b=await controller.createShape({kind:'ellipse',bounds:{x:80,y:20,width:30,height:40}});
    const sentinel=await controller.createShape({kind:'rectangle',bounds:{x:160,y:20,width:30,height:40}});
    const before=await controller.readObjectHierarchy();
    assert.equal(before.objects.length,3);
    const grouped=await controller.groupObjects({objectIds:[a.objectId,b.objectId],generation:before.generation});
    const hierarchy=await controller.readObjectHierarchy();
    const byId=id=>hierarchy.objects.find(o=>o.objectId===id);
    assert.equal(hierarchy.objects.length,4);
    assert.equal(byId(grouped.objectId).kind,'group');
    assert.equal(byId(a.objectId).parentId,grouped.objectId);
    assert.equal(byId(b.objectId).parentId,grouped.objectId);
    assert.equal(byId(sentinel.objectId).parentId,null);
    assert(hierarchy.objects.every(o=>o.selected===false));
    await assert.rejects(controller.transformObjects({objectIds:[a.objectId],matrix:[1,0,0,1,5,0],generation:before.generation}));
    assert.deepEqual(await controller.readObjectHierarchy(),hierarchy);
    const changed=await controller.transformObjects({objectIds:[a.objectId],matrix:[1,0,0,1,5,0],generation:hierarchy.generation});
    assert.equal(changed.changed,true);
    const after=await controller.readObjectHierarchy();
    const changedObject=after.objects.find(o=>o.objectId===a.objectId);
    assert.equal(changedObject.transform[4],byId(a.objectId).transform[4]+5);
    assert.deepEqual(after.objects.filter(o=>o.objectId!==a.objectId),hierarchy.objects.filter(o=>o.objectId!==a.objectId));
    assert.equal(after.selectionRevision,hierarchy.selectionRevision);
  } finally {await controller.close();}
});
