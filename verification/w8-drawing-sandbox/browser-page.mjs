import {createController,createWebCommandClient} from '/sdk/axiom.mjs';
import {runDrawingScript} from '/sandbox/index.mjs';
import {runExample,translationExample} from '/sandbox/example.mjs';
import {captureProjectBundle,openProjectBundle} from '/project-bundle.mjs';
const doc='11111111111111111111111111111111', target={sessionId:'w8',canvasId:'a',connectionId:'a'}, targetB={sessionId:'w8',canvasId:'b',connectionId:'b'};
const script=steps=>JSON.stringify({version:1,steps});
const assert=(ok,message)=>{if(!ok)throw Error(message);};
window.run=async()=>{
  const a=await createController({mount:document.querySelector('#a'),documentId:doc,permission:'localSingleUser'});
  const b=await createController({mount:document.querySelector('#b'),documentId:'22222222222222222222222222222222',permission:'localSingleUser'});
  let reopened;const client=createWebCommandClient();let allowA=true,allowB=false;
  client.register({target,controller:a,authorize:p=>allowA});client.register({target:targetB,controller:b,authorize:p=>allowB});
  try {
    const build=await a.readBuildInfo();
    assert(build.sourceRevision==='a2404742aac8c41001c6814a820cdb3196340298'&&build.dirty===false,'matching W6 Runtime');
    const denied=await runDrawingScript({client,target:targetB,script:script([{op:'read'}])});assert(denied.error==='LIVE_ACCESS_DENIED','board B isolation');
    const first=await runExample(client,target);assert(first.status==='complete','example: '+JSON.stringify(first));
    const scene=first.results[2].value.scene,png=first.results[3].value;assert(scene.objects.length===2,'two generated');assert(png.bytes.length>100&&png.mimeType==='image/png','preview');
    const edited=await runDrawingScript({client,target,...translationExample(scene.objects,15,5)});
    assert(edited.status==='complete','edit: '+JSON.stringify(edited));assert(edited.results[2].value.scene.objects[0].transform[4]===55,'edit readback');
    const revokeAfterRead={execute:async r=>{const result=await client.execute(r);if(r.command==='live_read')allowA=false;return result;}};
    const changedGrant=await runDrawingScript({client:revokeAfterRead,target,script:script([{op:'read'},{op:'patch',changes:[]}])});
    assert(changedGrant.error==='LIVE_ACCESS_DENIED','write grant rechecked');allowA=true;
    allowA=false;const revoked=await runDrawingScript({client,target,script:script([{op:'read'}])});assert(revoked.error==='LIVE_ACCESS_DENIED','revocation');allowA=true;
    const extra={...scene.objects[0],id:'10000000000000000000000000000003'};
    const bad={id:'10000000000000000000000000000004',kind:'text',transform:[1,0,0,1,20,180],content:'text',width:100,fontId:'99999999999999999999999999999999'};
    const partial=await runDrawingScript({client,target,script:script([{op:'read'},{op:'patch',changes:[{action:'add',after:extra},{action:'add',after:bad}]},{op:'read'}])});
    assert(partial.status==='stopped'&&partial.results[1].value.status==='failed','partial');
    const reread=await client.execute({command:'live_read',target});assert(reread.scene.objects.some(x=>x.id===extra.id),'partial committed prefix');
    let writes=0;const lost={execute:async r=>{const result=await client.execute(r);if(r.command==='live_patch'){writes++;throw Object.assign(Error('lost'),{code:'LIVE_WRITE_OUTCOME_UNKNOWN'});}return result;}};
    const fourth={...extra,id:'10000000000000000000000000000005'};
    const unknown=await runDrawingScript({client:lost,target,script:script([{op:'read'},{op:'patch',changes:[{action:'add',after:fourth}]},{op:'patch',changes:[]}])});
    assert(unknown.error==='LIVE_WRITE_OUTCOME_UNKNOWN'&&writes===1,'unknown not replayed');
    const read=await client.execute({command:'live_read',target});assert(read.scene.objects.some(x=>x.id===fourth.id),'unknown reconciled');
    const resources=(await a.resources.list()).entries.map(({resourceId,sha256})=>({resourceId,sha256}));
    const bytes=await captureProjectBundle(a,doc,'1');
    assert((await fetch('/copy',{method:'POST',body:bytes})).ok,'save copy');
    const saved=new Uint8Array(await (await fetch('/copy')).arrayBuffer());
    const host={open:async(options,snapshot)=>createController({mount:document.querySelector('#c'),documentId:options.documentId,permission:options.permission,restore:{bytes:snapshot,metadata:options.restore}})};
    reopened=(await openProjectBundle(host,saved)).controller;
    const reopenedScene=(await reopened.exportSceneJson()).scene;
    assert(JSON.stringify(reopenedScene.objects)===JSON.stringify(read.scene.objects),'save reopen objects');
    assert(JSON.stringify((await reopened.resources.list()).entries.map(({resourceId,sha256})=>({resourceId,sha256})))===JSON.stringify(resources),'save reopen resources');
    const fixture=new Uint8Array(await (await fetch('/fixture')).arrayBuffer());
    const makeHost=id=>({open:async(options,snapshot)=>createController({mount:document.querySelector(id),documentId:options.documentId,permission:options.permission,restore:{bytes:snapshot,metadata:options.restore}})});
    const {controller:resourceBoard,project}=await openProjectBundle(makeHost('#d'),fixture,{resolveResource:async entry=>{
      const route=entry.resourceId==='0202fc00000000000000000000000000'?'/font':entry.resourceId==='1003fc00000000000000000000000000'?'/font-exc':null;
      return route?new Uint8Array(await (await fetch(route)).arrayBuffer()):undefined;
    }});
    let resourceReopen,resourceCount;
    try {
      const rTarget={sessionId:'w8',canvasId:'resources',connectionId:'r'};
      client.register({target:rTarget,controller:resourceBoard,authorize:()=>true});
      const catalog=async c=>(await c.resources.list()).entries.map(({resourceId,sha256})=>({resourceId,sha256}));
      const beforeResources=await catalog(resourceBoard);resourceCount=beforeResources.length;assert(resourceCount>0,'fixture resources');
      const unsupported=await runDrawingScript({client,target:rTarget,script:script([{op:'read'}])});assert(unsupported.status==='stopped','unsupported scene rejected');
      const copy=await captureProjectBundle(resourceBoard,project.manifest.documentId,'4',project);
      assert((await fetch('/resource-copy',{method:'POST',body:copy})).ok,'resource save as');
      const savedResource=new Uint8Array(await (await fetch('/resource-copy')).arrayBuffer());
      resourceReopen=(await openProjectBundle(makeHost('#e'),savedResource)).controller;
      assert(JSON.stringify(await catalog(resourceReopen))===JSON.stringify(beforeResources),'resource hashes retained');
    } finally {await resourceBoard.close();if(resourceReopen)await resourceReopen.close();}
    return {build:{revision:build.sourceRevision,dirty:build.dirty,sdk:build.sdkVersion},objects:read.scene.objects.length,pngBytes:png.bytes.length,bundleBytes:bytes.length,partial:partial.results[1].value.failed,remainingFrom:partial.results[1].value.remainingFrom,unknownWrites:writes,resources:resourceCount};
  } finally {await a.close();await b.close();if(reopened)await reopened.close();}
};
