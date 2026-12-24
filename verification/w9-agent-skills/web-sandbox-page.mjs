import {createController,createWebCommandClient} from '/sdk/axiom.mjs';
import {runDrawingScript} from '/sandbox/index.mjs';
import {exampleScript,translationExample,createFlowAdapter} from '/sandbox/example.mjs';
import {planFlow} from '/layout/index.mjs';
import {captureProjectBundle,openProjectBundle} from '/project-bundle.mjs';

const assert=(condition,message)=>{if(!condition)throw Error(message);};
const equal=(a,b)=>JSON.stringify(a)===JSON.stringify(b);
const post=async(name,bytes)=>{const response=await fetch('/output/'+name,{method:'POST',body:bytes});assert(response.ok,'publish '+name+': '+response.status);};
const known=(value)=>value.results[2].value.scene;
const manifest=(catalog)=>catalog.entries.map(({resourceId,sha256})=>({resourceId,sha256}));
const receipts=run=>run.results[1].value.results.map(({id,status,commit})=>({id,status,commit}));

window.run=async()=>{
  const summary=[];
  for(const [style,doc] of [['calm','20000000000000000000000000000001'],['warm','20000000000000000000000000000002']]) {
    const mount=document.querySelector('#a'), reopenMount=document.querySelector('#b');
    const c=await createController({mount,documentId:doc,permission:'localSingleUser'});
    const target={sessionId:'w9',canvasId:style,connectionId:style}, client=createWebCommandClient();
    let reopened;const grants=[];
    try {
      client.register({target,controller:c,authorize:permission=>{grants.push(permission);return permission==='read'||permission==='write';}});
      const build=await c.readBuildInfo();
      assert(build.sourceRevision==='a2404742aac8c41001c6814a820cdb3196340298' && build.dirty===false,'W6 matching Web SDK');
      await c.fonts.load('noto-sans-latin');
      const changes=await (await fetch('/case/'+style)).json();
      // Reuse W8's parameterized example verbatim with W9's five-object template.
      const first=await runDrawingScript({client,target,script:exampleScript,params:JSON.stringify({changes})});
      assert(first.status==='complete','initial script '+JSON.stringify(first));
      assert(first.results[1].value.status==='applied' && first.results[1].value.results.length===5 &&
        first.results[1].value.results.every(x=>x.status==='applied'&&x.commit?.operationId),'five imports committed');
      const scene=known(first), labels=scene.objects.filter(o=>o.kind==='text').map(o=>o.content);
      assert(equal(labels,style==='calm'?['Discover','Deliver']:['Sketch','Review']),'substituted labels');
      for(const input of changes.filter(change=>change.after.kind==='shape')) {
        const shape=scene.objects.find(o=>o.id===input.after.id);
        assert(equal(shape.style.fill,input.after.style.fill.map(Math.fround)) && equal(shape.style.stroke,input.after.style.stroke.map(Math.fround)),'style readback');
      }
      const selected=scene.objects.filter(o=>o.kind==='shape'||o.kind==='text');
      assert(selected.length===4,'known flat objects');
      const editing=translationExample(selected,10,15);
      const edited=await runDrawingScript({client,target,...editing});
      assert(edited.status==='complete','batch '+JSON.stringify(edited));
      assert(edited.results[1].value.status==='applied' && edited.results[1].value.results.length===4 &&
        edited.results[1].value.results.every(x=>x.status==='applied'&&x.commit?.operationId),'batch commits');
      const batch=known(edited);
      for(const old of selected) {
        const next=batch.objects.find(o=>o.id===old.id);
        const expected={...old,transform:[...old.transform.slice(0,4),old.transform[4]+10,old.transform[5]+15]};
        assert(equal(next,expected),'batch readback '+old.id);
      }
      assert(equal(batch.objects.find(o=>o.kind==='connector'),scene.objects.find(o=>o.kind==='connector')),'bound connector retained');
      const batchPreview=await c.exportImage({format:'png',bounds:[0,0,460,190],padding:0,background:[1,1,1,1]});
      await post(style+'-before-layout.png',batchPreview.bytes);

      // The host explicitly chooses this virtual region and these two root
      // shapes from the authorized complete read. It does not infer hierarchy.
      const shapes=batch.objects.filter(o=>o.kind==='shape');
      const request={frame:[40,5,500,250],children:shapes.map(o=>({id:o.id,rect:[o.transform[4],o.transform[5],o.width,o.height]})),
        direction:'horizontal',padding:[30,30,30,30],gap:80,align:'center',distribution:'packed'};
      const plan=planFlow(request);
      assert(plan.length===2 && plan.every(p=>p.matrix[4]===20 && p.matrix[5]===15),'actual W7 translations');
      const layoutScript=JSON.stringify({version:1,steps:[{op:'read'},{op:'layout',request:{$param:'flow'}},{op:'read'},{op:'preview'}]});
      const layout=await runDrawingScript({client,target,script:layoutScript,params:JSON.stringify({flow:request}),layoutAdapter:createFlowAdapter(planFlow,shapes)});
      assert(layout.status==='complete','W7/W8 layout '+JSON.stringify(layout));
      assert(layout.results[1].value.status==='applied' && layout.results[1].value.results.length===2 &&
        layout.results[1].value.results.every(x=>x.status==='applied'&&x.commit?.operationId),'layout committed');
      const laidOut=known(layout);
      for(const shape of shapes) {
        const move=plan.find(p=>p.id===shape.id), actual=laidOut.objects.find(o=>o.id===shape.id);
        const expected={...shape,transform:[...shape.transform.slice(0,4),shape.transform[4]+move.matrix[4],shape.transform[5]+move.matrix[5]]};
        assert(equal(actual,expected),'layout changes only world translation '+shape.id);
      }
      // Labels are separate roots. A second W8 batch explicitly moves them;
      // these separate commits are not atomic with the shape layout.
      const labelsBefore=laidOut.objects.filter(o=>o.kind==='text');
      const labelEdit=await runDrawingScript({client,target,...translationExample(labelsBefore,20,15)});
      assert(labelEdit.status==='complete' && labelEdit.results[1].value.status==='applied' &&
        labelEdit.results[1].value.results.length===2 && labelEdit.results[1].value.results.every(x=>x.status==='applied'&&x.commit?.operationId),'label move');
      const final=known(labelEdit);
      for(const old of labelsBefore) {
        const expected={...old,transform:[...old.transform.slice(0,4),old.transform[4]+20,old.transform[5]+15]};
        assert(equal(final.objects.find(o=>o.id===old.id),expected),'label translation only');
      }
      for(const shape of laidOut.objects.filter(o=>o.kind==='shape'))
        assert(equal(final.objects.find(o=>o.id===shape.id),shape),'label move preserves shape');
      assert(equal(final.objects.find(o=>o.kind==='connector'),batch.objects.find(o=>o.kind==='connector')),'layout retains connector binding');
      const shot=labelEdit.results[3].value;
      assert(shot.mimeType==='image/png' && shot.bytes.length>100,'sandbox preview');
      await post(style+'-sandbox.png',shot.bytes);
      const fixed=await c.exportImage({format:'png',bounds:[0,0,460,190],padding:0,background:[1,1,1,1]});
      assert(!equal(Array.from(fixed.bytes),Array.from(batchPreview.bytes)),'layout changed preview');
      await post(style+'-preview.png',fixed.bytes);
      const resources=manifest(await c.resources.list());
      const bytes=await captureProjectBundle(c,doc,'1');
      assert(String.fromCharCode(...bytes.subarray(0,4))==='AXMB','AXMB magic');
      await post(style+'.axiom',bytes);
      const host={open:async(options,snapshot)=>createController({mount:reopenMount,documentId:options.documentId,
        permission:options.permission,restore:{bytes:snapshot,metadata:options.restore}})};
      const saved=new Uint8Array(await (await fetch('/output/'+style+'.axiom')).arrayBuffer());
      reopened=(await openProjectBundle(host,saved)).controller;
      const after=(await reopened.exportSceneJson()).scene;
      assert(equal(after,final),'project reopened exact scene');
      assert(equal(manifest(await reopened.resources.list()),resources),'resource metadata');
      const fixedAfter=await reopened.exportImage({format:'png',bounds:[0,0,460,190],padding:0,background:[1,1,1,1]});
      assert(equal(Array.from(fixed.bytes),Array.from(fixedAfter.bytes)),'render after reopen');
      const nextBasis=await reopened.readSceneBasis();
      const before=after.objects.find(o=>o.kind==='text');
      const again=await reopened.applyScenePatch([{action:'update',before,after:{...before,content:'Ready'}}],{basis:nextBasis});
      assert(again.status==='applied','reopened edit');
      assert((await reopened.exportSceneJson()).scene.objects.find(o=>o.id===before.id).content==='Ready','reopened edit readback');
      assert(grants.includes('read') && grants.includes('write'),'host grants checked');
      summary.push({style,labels,initialObjects:scene.objects.length,editedObjects:selected.length,layoutRequest:request,layoutPlan:plan,
        operations:{initial:receipts(first),batch:receipts(edited),layout:receipts(layout),labels:receipts(labelEdit)},
        ids:final.objects.map(o=>o.id),resources,grants,previewBytes:shot.bytes.length,bundleBytes:bytes.length,
        sdk:{revision:build.sourceRevision,dirty:build.dirty,version:build.sdkVersion}});
    } finally {if(reopened)await reopened.close();await c.close();}
  }
  return summary;
};
